#include <Arduino.h>
#include "WireLink.h"
#include "TouchHid.h"
#include "ConfigBluetooth.h"
#include "JoystickMotion.h"
#include "ProfileStore.h"

USBHID hid;
TouchHid touch(hid);
HardwareSerial &boardUart = Serial1;
pm::Reader reader;
pm::Reader diagnosticReader;
ProfileStore profileStore;
constexpr uint16_t axisMax = 32767;
constexpr uint16_t unplacedAxis = 0xffff;
constexpr uint8_t headerSize = 27;
constexpr uint8_t maxActions = (pm::Max - headerSize) / 7;
struct Point { float x, y; };
struct Binding {
  uint8_t key;
  uint16_t x, y, radius;
  bool repeatedTouch;
  bool placed() const { return x != unplacedAxis; }
};
struct Profile {
  uint8_t rotation, directions[4], count;
  uint16_t width, height;
  float speedX, speedY, radius;
  uint8_t sprintKey;
  float sprintExtra;
  Point center, low, high, cameraStartLow, cameraStartHigh;
  uint8_t touchIntervalMs = 1;
  mapping::Motion motion;
  Binding actions[maxActions];
  mapping::Rule rules[maxActions];
  uint8_t cursorRules[maxActions];
};
Profile profile;
uint8_t mode = 0;
uint32_t lastLink = 0;
bool hasProfile = false, storage = false;
size_t storedProfileBytes = 0;
size_t lastSaveBytes = 0, lastSaveVerified = 0;
esp_err_t lastSaveError = ESP_OK;
bool paused = false, keyArmed = false, mouseArmed = false;
bool joystick = false, joyReleasePending = false, camera = false;
JoystickMotion joyMotion;
uint8_t keys[7] = {}, mouseButtons = 0;
uint8_t states[maxActions] = {};
bool duplicateHeld[maxActions] = {};
bool automationHeld[maxActions] = {};
bool cursorRuleHeld[maxActions] = {};
bool cursorSwitchPending = false, tapDown = false;
uint8_t tapQueue[maxActions] = {}, tapCount = 0;
uint32_t tapNextAt = 0;
constexpr uint8_t automationId = 64;
constexpr uint8_t queuedTapId = 65;
int automation = -1;
uint8_t automationStep = 0;
bool automationDown = false;
uint32_t automationNextAt = 0;
Point joyPoint = {}, joyCenter = {}, viewPoint = {}, pending = {};
float joyRangeScale = 1.f;
uint32_t keyboardPackets = 0, mousePackets = 0;
uint32_t lastCameraMotion = 0, cameraIdleReleases = 0;
uint32_t wheelUpUntil = 0, wheelDownUntil = 0;
constexpr uint32_t WheelPulseMs = 50;
Point dragPoint[maxActions] = {};
uint16_t cameraIdleMs = 80;
bool cameraInputActive = false;
constexpr uint8_t cursorId = 3;
constexpr uint32_t cursorWaitMs = 30000;
bool cursorRequested = false, cursorDown = false, cursorArmed = false, cursorDirty = false;
bool cursorConnectedWhileMapping = false;
uint32_t cursorStarted = 0, cursorSentAt = 0;
Point cursorPoint = {};
ConfigBluetooth::Screen cursorGeometry = {};
uint32_t cursorMoves = 0, cursorSends = 0, cursorDeferrals = 0;

bool uniqueAction(const Profile &value, uint8_t index) {
  for (uint8_t i = 0; i < value.count; ++i)
    if (i != index && value.actions[i].key == value.actions[index].key) return false;
  return true;
}

bool decodeOptions(const uint8_t *p, size_t n, Profile &out, bool hasHoldOptions, bool hasExtraOptions) {
  const size_t ruleCountOffset = (hasHoldOptions ? 23 : 17) + (hasExtraOptions ? 2 : 0);
  if (n <= ruleCountOffset) return false;
  auto &m = out.motion;
  m.joyStartPercent = p[0]; m.joyAngle = p[1]; m.joyAmplitude = p[2]; m.toggle = p[3]; m.cameraBounds = p[4];
  m.joyInterval = {pm::u16(p+5), pm::u16(p+7)};
  m.turnDuration = {pm::u16(p+9), pm::u16(p+11)};
  m.cameraIdle = {pm::u16(p+13), pm::u16(p+15)};
  if (hasHoldOptions) {
    m.joyHoldAngle = p[17];
    m.joyHoldAmplitude = p[18];
    m.joyHoldInterval = {pm::u16(p+19), pm::u16(p+21)};
    if (m.joyHoldAngle > 30 || m.joyHoldAmplitude > 30 || !mapping::valid(m.joyHoldInterval, 10, 500))
      return false;
  }
  if (m.joyStartPercent > 99 || m.joyEndPercent > 90 || m.joyAngle > 30 || m.joyAmplitude > 30 ||
      m.toggle < 4 || m.toggle >= 0xA0 || m.cameraBounds > 1 || !mapping::valid(m.joyInterval, 10, 500) ||
      !mapping::valid(m.turnDuration, 0, 500) || !mapping::valid(m.cameraIdle, 16, 2000))
    return false;
  if (hasExtraOptions) {
    if (!hasHoldOptions) return false;
    const uint8_t interval = p[ruleCountOffset - 2];
    const uint8_t joyEnd = p[ruleCountOffset - 1];
    if ((interval != 1 && interval != 2 && interval != 4 && interval != 8) || joyEnd > 90) return false;
    out.touchIntervalMs = interval;
    m.joyEndPercent = joyEnd;
  }
  for (auto key : out.directions) if (key == m.toggle) return false;
  if (out.sprintKey == m.toggle) return false;
  for (uint8_t i = 0; i < out.count; ++i)
    if (out.actions[i].key == m.toggle) return false;
  const auto ruleCount = p[ruleCountOffset];
  size_t offset = ruleCountOffset + 1;
  for (uint8_t i = 0; i < ruleCount; ++i) {
    if (n - offset < 2) return false;
    const uint8_t index = p[offset++], type = p[offset++];
    if (index >= out.count || !type || out.rules[index].type) return false;
    auto &rule = out.rules[index];
    rule.type = type;
    if (type <= (mapping::ShowCursor | mapping::HideCursor)) {
      uint8_t first = 0;
      while (out.actions[first].key != out.actions[index].key) ++first;
      out.cursorRules[first] |= type;
      continue;
    }
    if (type == mapping::MouseDrag) {
      if (!uniqueAction(out, index) || !out.actions[index].placed() || n - offset < 5) return false;
      offset += 5;
      continue;
    }
    if (!uniqueAction(out, index) ||
        (type == mapping::Repeat ? !out.actions[index].placed() : type != mapping::Macro)) return false;
    if (n - offset < 5) return false;
    rule.gap = {pm::u16(p+offset), pm::u16(p+offset+2)};
    rule.count = p[offset+4];
    offset += 5;
    if (!mapping::valid(rule.gap, 10, 5000) || rule.count > mapping::MaxSteps ||
        (type == mapping::Macro) != (rule.count > 0) || n - offset < rule.count) return false;
    for (uint8_t step = 0; step < rule.count; ++step) {
      if (p[offset] >= out.count || !out.actions[p[offset]].placed()) return false;
      rule.steps[step] = p[offset++];
    }
  }
  return offset == n;
}

void reportStatus() {
  Serial.printf("PM2 mode=%c profile=%u rotation=%u size=%ux%u paused=%u key_armed=%u mouse_armed=%u key_packets=%lu mouse_packets=%lu link_age=%lu\n",
                mode ? mode : '-', unsigned(hasProfile), unsigned(profile.rotation), unsigned(profile.width), unsigned(profile.height),
                unsigned(paused), unsigned(keyArmed), unsigned(mouseArmed), static_cast<unsigned long>(keyboardPackets),
                static_cast<unsigned long>(mousePackets), static_cast<unsigned long>(millis() - lastLink));
  touch.printStatus();
  Serial.printf("PM2 VIEW bounds=%.0f,%.0f,%.0f,%.0f gain=%.3f,%.3f joystick=%.0f,%.0f sprint=%u extra=%.3f\n",
                profile.low.x, profile.low.y, profile.high.x, profile.high.y, profile.speedX, profile.speedY,
                profile.center.x, profile.center.y, unsigned(profile.sprintKey), profile.sprintExtra);
  Serial.printf("PM2 CAMERA active=%u idle_releases=%lu\n", unsigned(camera), static_cast<unsigned long>(cameraIdleReleases));
  Serial.printf("PM2 CAMERA_START bounds=%.1f,%.1f,%.1f,%.1f\n",
                profile.cameraStartLow.x, profile.cameraStartLow.y,
                profile.cameraStartHigh.x, profile.cameraStartHigh.y);
  Serial.printf("PM2 CURSOR waiting=%u ready=%u down=%u connected_while_mapping=%u\n",
                unsigned(cursorRequested && !cursorGeometry.width),
                unsigned(cursorRequested && cursorGeometry.width), unsigned(cursorDown),
                unsigned(cursorConnectedWhileMapping));
  Serial.printf("PM2 OPTIONS build=1.3.7-touch-rate joy_start=%u idle=%u-%u touch_ms=%u toggle=%u cursor_moves=%lu cursor_sent=%lu cursor_deferred=%lu\n",
                unsigned(profile.motion.joyStartPercent), unsigned(profile.motion.cameraIdle.low),
                unsigned(profile.motion.cameraIdle.high), unsigned(profile.touchIntervalMs), unsigned(profile.motion.toggle),
                static_cast<unsigned long>(cursorMoves), static_cast<unsigned long>(cursorSends),
                static_cast<unsigned long>(cursorDeferrals));
  Serial.printf("PM2 STORAGE ready=%u bytes=%u loaded=%u\n",
                unsigned(storage), unsigned(storedProfileBytes), unsigned(hasProfile));
  Serial.printf("PM2 STORE_TEST error=%s bytes=%u verified=%u\n",
                esp_err_to_name(lastSaveError), unsigned(lastSaveBytes), unsigned(lastSaveVerified));
}

bool decodeProfile(const uint8_t *p, size_t n, Profile &out) {
  if (n < headerSize || p[0] < 1 || p[0] > 18 || p[1] > 3) return false;
  const bool extended = p[0] >= 9;
  const bool modern = p[0] >= 5;
  const bool hasRadius = p[0] >= 3;
  const bool dual = p[0] % 2 == 0;
  const bool hasCameraStart = p[0] >= 7;
  const size_t baseHeader = headerSize + (dual ? 2 : 0) + (modern ? 3 : 0);
  const size_t header = baseHeader + (hasCameraStart ? pm::CameraStartBytes : 0);
  const size_t actionBytes = hasRadius ? 7 : 5;
  if (n > (extended ? pm::MaxSavedProfile : pm::Max + (hasCameraStart ? pm::CameraStartBytes : 0))) return false;
  if (n < header || p[header - 1] > maxActions) return false;
  const size_t baseEnd = header + actionBytes * p[header - 1];
  if (baseEnd > n || (!extended && baseEnd != n)) return false;
  uint16_t w = pm::u16(p + 2), h = pm::u16(p + 4), r = pm::u16(p + 14);
  uint16_t speedX = pm::u16(p + 24), speedY = dual ? pm::u16(p + 26) : speedX;
  if (!w || !h || !r || r > axisMax || speedX < 100 || speedX > 8000 || speedY < 100 || speedY > 8000) return false;
  for (int i : {10, 12, 16, 18, 20, 22}) if (pm::u16(p + i) > axisMax) return false;
  if (pm::u16(p + 16) >= pm::u16(p + 20) || pm::u16(p + 18) >= pm::u16(p + 22)) return false;
  for (size_t i = header; i < baseEnd; i += actionBytes) {
    const uint16_t x = pm::u16(p + i + 1), y = pm::u16(p + i + 3);
    const uint16_t radius = hasRadius ? pm::u16(p + i + 5) : 0;
    const bool unplaced = p[0] >= 15 && x == unplacedAxis && y == unplacedAxis && radius == 0;
    if (!p[i] || (!unplaced && (x > axisMax || y > axisMax || radius > axisMax))) return false;
  }
  out = {};
  out.touchIntervalMs = 1;
  out.rotation = p[1]; out.width = w; out.height = h;
  memcpy(out.directions, p + 6, 4);
  out.center = {float(pm::u16(p + 10)), float(pm::u16(p + 12))};
  out.radius = float(r) / axisMax;
  out.low = {float(pm::u16(p + 16)), float(pm::u16(p + 18))};
  out.high = {float(pm::u16(p + 20)), float(pm::u16(p + 22))};
  out.speedX = speedX / 1000.f; out.speedY = speedY / 1000.f;
  // The legacy header length includes the byte position occupied by the
  // action count, so the three sprint bytes begin at header - 4.
  out.sprintKey = modern ? p[baseHeader - 4] : 0xA1;  // Shift for legacy profiles.
  out.sprintExtra = modern ? float(pm::u16(p + baseHeader - 3)) / axisMax : .5f;
  if (modern && (out.sprintKey == 0 || out.sprintExtra < 0.f || out.sprintExtra > 1.f)) return false;
  out.cameraStartLow = out.cameraStartHigh = {(out.low.x + out.high.x) / 2, (out.low.y + out.high.y) / 2};
  if (hasCameraStart) {
    const uint8_t *range = p + baseHeader - 1;
    uint16_t x0 = pm::u16(range), y0 = pm::u16(range + 2);
    uint16_t x1 = pm::u16(range + 4), y1 = pm::u16(range + 6);
    if (x0 >= x1 || y0 >= y1 || x1 > axisMax || y1 > axisMax) return false;
    float scaleX = (out.high.x - out.low.x) / axisMax;
    float scaleY = (out.high.y - out.low.y) / axisMax;
    out.cameraStartLow = {out.low.x + x0 * scaleX, out.low.y + y0 * scaleY};
    out.cameraStartHigh = {out.low.x + x1 * scaleX, out.low.y + y1 * scaleY};
  }
  out.count = p[header - 1];
  for (uint8_t i = 0; i < out.count; ++i) {
    const uint8_t *a = p + header + actionBytes * i;
    out.actions[i] = {a[0], pm::u16(a + 1), pm::u16(a + 3), hasRadius ? pm::u16(a + 5) : uint16_t(0), false};
    if (!out.actions[i].placed()) continue;
    for (uint8_t previous = 0; previous < i; ++previous) {
      auto &other = out.actions[previous];
      if (other.key == a[0] && other.placed())
        out.actions[i].repeatedTouch = other.repeatedTouch = true;
    }
  }
  if (!extended) return true;
  if (!decodeOptions(p + baseEnd, n - baseEnd, out, p[0] >= 13, p[0] >= 17)) return false;
  if (!out.motion.cameraBounds) {
    out.low = {0, 0};
    out.high = {float(axisMax), float(axisMax)};
  }
  return true;
}

void releaseLocal() {
  touch.release();
  joystick = joyReleasePending = camera = false;
  pending = {};
  cameraInputActive = false;
  memset(states, 0, sizeof(states));
  memset(duplicateHeld, 0, sizeof(duplicateHeld));
  memset(automationHeld, 0, sizeof(automationHeld));
  memset(cursorRuleHeld, 0, sizeof(cursorRuleHeld));
  cursorSwitchPending = tapDown = false;
  automation = -1;
  automationDown = false;
  tapCount = 0;
  wheelUpUntil = wheelDownUntil = 0;
  keyArmed = mouseArmed = false;
}

void resetCursorInput() {
  cursorRequested = cursorDown = cursorArmed = false;
  cursorGeometry = {};
  releaseLocal();
  if (hasProfile) touch.setRotation(profile.rotation);
}

void closeCursor() {
  if (!cursorRequested && !cursorConnectedWhileMapping) return;
  cursorConnectedWhileMapping = false;
  configBluetooth.closeCursor();
  resetCursorInput();
}

void setMode(uint8_t next) {
  if (next == mode) return;
  closeCursor();
  paused = false;
  releaseLocal();
  memset(keys, 0, sizeof(keys));
  mouseButtons = 0;
  mode = next;
  if (mode == pm::Local && hasProfile) touch.setRotation(profile.rotation);
}

bool keyDown(uint8_t code) {
  if (code >= 0xA0 && code <= 0xA4) {
    const uint8_t bit[] = {1, 2, 4, 8, 16};
    const uint8_t mask = bit[code - 0xA0];
    return keys[0] & (mask | (mask << 4));
  }
  for (int i = 1; i < 7; ++i) if (keys[i] == code) return code > 3;
  return false;
}

bool emit(uint8_t action, uint8_t id, Point p, uint8_t orientation) {
  return touch.event(action, id, lroundf(constrain(p.x, 0.f, float(axisMax))),
                     lroundf(constrain(p.y, 0.f, float(axisMax))), false, orientation);
}
bool emit(uint8_t action, uint8_t id, Point p) { return emit(action, id, p, 0xFF); }

void setPaused(bool value) {
  paused = value;
  resetCursorInput();
  if (!paused) {
    const auto screen = configBluetooth.cursorScreen();
    cursorConnectedWhileMapping = screen.width != 0;
    if (cursorConnectedWhileMapping) {
      configBluetooth.notifyCursor(0, 0, false, screen.rotation, false);
      cursorSentAt = millis();
    } else configBluetooth.closeCursor();
  } else {
    cursorConnectedWhileMapping = false;
    if (!configBluetooth.openCursor()) return;
    cursorRequested = true;
    cursorDirty = true;
    cursorStarted = millis();
    cursorPoint = {axisMax / 2.0f, axisMax / 2.0f};
  }
}

void updateCursorInput(int16_t dx, int16_t dy, bool left) {
  if (!cursorGeometry.width || !configBluetooth.cursorScreen().width) return;
  Point next = {constrain(cursorPoint.x + dx * float(axisMax) / cursorGeometry.width, 0.f, float(axisMax)),
                constrain(cursorPoint.y + dy * float(axisMax) / cursorGeometry.height, 0.f, float(axisMax))};
  bool moved = next.x != cursorPoint.x || next.y != cursorPoint.y;
  if (moved) { cursorPoint = next; cursorDirty = true; ++cursorMoves; }
  // A button held while switching modes must be released before the first click.
  if (!cursorArmed) { cursorArmed = !left; return; }
  if (cursorDown && moved && !emit(2, cursorId, cursorPoint)) {
    cursorDown = cursorArmed = false;
    return;
  }
  if (left && !cursorDown) {
    cursorDown = emit(0, cursorId, cursorPoint);
    cursorArmed = cursorDown;
    cursorDirty = true;
  } else if (!left && cursorDown && touch.tryReleaseContact(cursorId)) {
    cursorDown = false;
    cursorDirty = true;
  }
}

void updateCursor() {
  if (!cursorRequested && !cursorConnectedWhileMapping) return;
  auto geometry = configBluetooth.cursorScreen();
  uint32_t now = millis();
  if (!geometry.width) {
    if (cursorConnectedWhileMapping || cursorGeometry.width || now - cursorStarted >= cursorWaitMs) closeCursor();
    return;
  }
  if (cursorConnectedWhileMapping) {
    if (now - cursorSentAt >= 200) {
      configBluetooth.notifyCursor(0, 0, false, geometry.rotation, false);
      cursorSentAt = now;
    }
    return;
  }
  if (geometry.width != cursorGeometry.width || geometry.height != cursorGeometry.height ||
      geometry.rotation != cursorGeometry.rotation) {
    touch.release();
    cursorDown = cursorArmed = false;
    cursorGeometry = geometry;
    touch.setRotation(geometry.rotation);
    cursorDirty = true;
  }
  if (now - cursorSentAt >= (cursorDirty ? 8u : 200u)) {
    if (configBluetooth.notifyCursor(lroundf(cursorPoint.x), lroundf(cursorPoint.y), cursorDown, geometry.rotation, true)) {
      cursorDirty = false;
      ++cursorSends;
    } else ++cursorDeferrals;
    cursorSentAt = now;
  }
}

Point actionPoint(const Binding &b) {
  Point point = {float(b.x), float(b.y)};
  if (b.radius) {
    const float angle = random(0, 1000000) * 0.000006283185307f;
    const float distance = sqrtf(random(0, 1000000) * 0.000001f) * axisMax *
                           (float(b.radius) / axisMax) * min(profile.width, profile.height);
    point.x = constrain(point.x + cosf(angle) * distance / profile.width, 0.f, float(axisMax));
    point.y = constrain(point.y + sinf(angle) * distance / profile.height, 0.f, float(axisMax));
  }
  return point;
}

bool bindingDown(const Binding &b) {
  if (b.key >= 0xB0 && b.key <= 0xB4)
    return mouseArmed && (mouseButtons & (1 << (b.key - 0xB0)));
  if (b.key == 0xB5)
    return mouseArmed && wheelUpUntil && int32_t(wheelUpUntil - millis()) > 0;
  if (b.key == 0xB6)
    return mouseArmed && wheelDownUntil && int32_t(wheelDownUntil - millis()) > 0;
  return keyArmed && keyDown(b.key);
}

bool mouseDragHeld() {
  for (uint8_t i = 0; i < profile.count; ++i)
    if (profile.rules[i].type == mapping::MouseDrag && bindingDown(profile.actions[i])) return true;
  return false;
}

void moveDragTouches(int16_t dx, int16_t dy) {
  for (uint8_t i = 0; i < profile.count; ++i) {
    if (profile.rules[i].type != mapping::MouseDrag || states[i] != 1) continue;
    Point next = {
      constrain(dragPoint[i].x + dx * profile.speedX * axisMax / profile.width, 0.f, float(axisMax)),
      constrain(dragPoint[i].y + dy * profile.speedY * axisMax / profile.height, 0.f, float(axisMax))
    };
    if ((next.x != dragPoint[i].x || next.y != dragPoint[i].y) &&
        emit(2, i + 4, next, profile.rotation))
      dragPoint[i] = next;
  }
}

void updateAutomation() {
  if (automation < 0) return;
  const auto &rule = profile.rules[automation];
  const bool repeat = rule.type == mapping::Repeat;
  if (repeat && !bindingDown(profile.actions[automation])) {
    if (!automationDown || touch.tryReleaseContact(automationId)) {
      automation = -1;
      automationDown = false;
    }
    return;
  }
  const uint32_t now = millis();
  if (int32_t(now - automationNextAt) < 0) return;
  if (automationDown) {
    if (!touch.tryReleaseContact(automationId)) return;
    automationDown = false;
    if (!repeat && ++automationStep == rule.count) {
      automation = -1;
      return;
    }
    automationNextAt = now + rule.gap.sample();
  } else {
    const auto &target = profile.actions[repeat ? automation : rule.steps[automationStep]];
    if (!emit(0, automationId, actionPoint(target))) return;
    automationDown = true;
    automationNextAt = now + 14;
  }
}

void updateDuplicateTaps() {
  if (!tapCount || int32_t(millis() - tapNextAt) < 0) return;
  const uint8_t index = tapQueue[0];
  if (!tapDown) {
    if (!emit(0, queuedTapId, actionPoint(profile.actions[index]))) return;
    tapDown = true;
    return;
  }
  if (!touch.tryReleaseContact(queuedTapId)) return;
  tapDown = false;
  for (uint8_t i = 1; i < tapCount; ++i) tapQueue[i - 1] = tapQueue[i];
  --tapCount;
  tapNextAt = millis() + 10;
}

bool updateButtons() {
  bool down[maxActions] = {};
  bool releasingTouch = false;
  uint8_t releasedHideKeys[maxActions];
  uint8_t releasedHideCount = 0;
  for (uint8_t i = 0; i < profile.count; ++i) {
    auto &b = profile.actions[i];
    uint8_t type = profile.rules[i].type;
    bool pressed = bindingDown(b);
    if (profile.cursorRules[i] & (paused ? mapping::HideCursor : mapping::ShowCursor)) {
      if (!pressed && cursorRuleHeld[i]) {
        if (paused) releasedHideKeys[releasedHideCount++] = b.key;
        else cursorSwitchPending = true;
      }
      cursorRuleHeld[i] = pressed;
    }
    if (paused) continue;
    if (b.repeatedTouch) {
      if (pressed && !duplicateHeld[i] && tapCount < maxActions) tapQueue[tapCount++] = i;
      duplicateHeld[i] = pressed;
      continue;
    }
    if (type == mapping::Repeat || type == mapping::Macro) {
      if (pressed && !automationHeld[i] && automation < 0) {
        automation = i;
        automationStep = 0;
        automationNextAt = millis();
      }
      automationHeld[i] = pressed;
      continue;
    }
    if (!b.placed()) continue;
    down[i] = pressed;
    if (!down[i] && states[i]) {
      if (states[i] == 1 && !touch.tryReleaseContact(i + 4)) {
        releasingTouch = true;
        continue;
      }
      states[i] = 0;
    }
  }
  if (releasedHideCount) {
    // Switching modes clears queued touches, so add the taps after resuming.
    setPaused(false);
    tapNextAt = millis();
    for (uint8_t i = 0; i < profile.count; ++i) {
      const auto &b = profile.actions[i];
      if (b.placed() && memchr(releasedHideKeys, b.key, releasedHideCount)) tapQueue[tapCount++] = i;
    }
    return true;
  }
  if (cursorSwitchPending && !tapCount && !releasingTouch) {
    setPaused(!paused);
    return true;
  }
  uint8_t count = 0;
  for (uint8_t i = 0; i < profile.count; ++i) count += states[i] == 1;
  for (uint8_t i = 0; i < profile.count; ++i) if (down[i] && !states[i]) {
    auto &b = profile.actions[i];
    Point point = actionPoint(b);
    if (profile.rules[i].type == mapping::MouseDrag) dragPoint[i] = point;
    states[i] = (count < 8 && emit(0, i + 4, point, profile.rotation)) ? 1 : 2;
    count += states[i] == 1;
  }
  return false;
}

void updateJoystick() {
  bool directions[4];
  bool any = false;
  for (int i = 0; i < 4; ++i) any |= directions[i] = keyArmed && keyDown(profile.directions[i]);
  if (!any && joystick) joyReleasePending = true;
  if (joyReleasePending) {
    if (!touch.tryReleaseContact(1)) return;
    joystick = joyReleasePending = false;
  }
  if (!any) return;
  const int dx = int(directions[3]) - directions[1];
  // S wins over W so W+S never accidentally triggers a forward sprint.
  const int dy = directions[2] ? 1 : directions[0] ? -1 : 0;
  const bool sprint = directions[0] && !directions[2] && keyDown(profile.sprintKey);
  float magnitude = sprint ? 1.f + profile.sprintExtra : 1.f;
  if (dx && dy) magnitude *= 0.70710678f;
  const uint32_t now = millis();
  const float radius = axisMax * profile.radius * min(profile.width, profile.height);
  const float radiusX = radius / profile.width;
  const float radiusY = radius / profile.height;
  if (!joystick) {
    joyCenter = profile.center;
    if (profile.motion.joyStartPercent) {
      float angle = random(1000000) * 0.000006283185307f;
      float distance = sqrtf(random(1000000) * .000001f) * radius *
                       profile.motion.joyStartPercent / 100;
      joyCenter.x += cosf(angle) * distance / profile.width;
      joyCenter.y += sinf(angle) * distance / profile.height;
    }
    // The random start is the new centre of the joystick range. Keep the
    // whole range inside the screen instead of clipping the far side.
    joyCenter.x = constrain(joyCenter.x, radiusX, float(axisMax) - radiusX);
    joyCenter.y = constrain(joyCenter.y, radiusY, float(axisMax) - radiusY);
    joyRangeScale = profile.motion.joyEndPercent
      ? 1.f - random(profile.motion.joyEndPercent + 1) / 100.f : 1.f;
    joyPoint = joyCenter;
    if (!emit(0, 1, joyPoint)) return;
    joystick = true;
    joyMotion.begin(now, random(24000), profile.motion);
  }
  joyMotion.aim({magnitude * dx, magnitude * dy}, now);
  if (!joyMotion.sampleDue(now)) return;
  const auto offset = joyMotion.position(now, sprint);
  const float rangeX = radiusX * joyRangeScale;
  const float rangeY = radiusY * joyRangeScale;
  Point next = {
    float(lroundf(constrain(joyCenter.x + rangeX * offset.x, 0.f, float(axisMax)))),
    float(lroundf(constrain(joyCenter.y + rangeY * offset.y, 0.f, float(axisMax))))
  };
  if (next.x != joyPoint.x || next.y != joyPoint.y) {
    if (emit(2, 1, next)) joyPoint = next;
    else joystick = false;
  }
}

void updateCamera() {
  if (uint32_t(millis() - lastCameraMotion) >= cameraIdleMs) {
    pending = {};
    // Retry if the USB queue is full instead of clearing other contacts.
    if (camera && touch.tryReleaseContact(2)) {
      camera = false;
      ++cameraIdleReleases;
    }
    if (!camera) cameraInputActive = false;
    return;
  }
  if (fabsf(pending.x) < 0.5f * axisMax / profile.width && fabsf(pending.y) < 0.5f * axisMax / profile.height) return;
  if (!camera) {
    viewPoint = profile.cameraStartLow;
    if (profile.cameraStartHigh.x > viewPoint.x) {
      const float x = (random(1000000) + .5f) * .000001f;
      const float y = (random(1000000) + .5f) * .000001f;
      viewPoint.x += (profile.cameraStartHigh.x - viewPoint.x) * x;
      viewPoint.y += (profile.cameraStartHigh.y - viewPoint.y) * y;
    }
    camera = emit(0, 2, viewPoint);
    return;
  }
  float tx = pending.x ? ((pending.x > 0 ? profile.high.x : profile.low.x) - viewPoint.x) / pending.x : 1;
  float ty = pending.y ? ((pending.y > 0 ? profile.high.y : profile.low.y) - viewPoint.y) / pending.y : 1;
  float portion = min(1.f, min(tx, ty));
  if (portion < 0.00001f) {
    if (touch.tryReleaseContact(2)) camera = false;
    return;
  }
  Point next = {constrain(viewPoint.x + pending.x * portion, profile.low.x, profile.high.x),
                constrain(viewPoint.y + pending.y * portion, profile.low.y, profile.high.y)};
  if (!emit(2, 2, next)) { camera = false; pending = {}; return; }
  viewPoint = next;
  pending = {pending.x * (1 - portion), pending.y * (1 - portion)};
}

bool saveProfile(const uint8_t *p, size_t n) {
  lastSaveBytes = n;
  lastSaveVerified = 0;
  Profile decoded;
  if (!storage) { lastSaveError = ESP_ERR_INVALID_STATE; return false; }
  if (!decodeProfile(p, n, decoded)) { lastSaveError = ESP_ERR_INVALID_ARG; return false; }
  lastSaveError = profileStore.save(p, n);
  if (lastSaveError != ESP_OK) return false;
  lastSaveVerified = n;
  storedProfileBytes = n;
  {
    closeCursor();
    releaseLocal(); profile = decoded; hasProfile = true;
    touch.setMoveIntervalMs(profile.touchIntervalMs);
    if (mode == pm::Local) touch.setRotation(profile.rotation);
  }
  return true;
}

void config(const uint8_t *p, size_t n) {
  uint8_t ok = saveProfile(p, n);
  pm::send(boardUart, pm::Ack, &ok, 1);
}

void packet(uint8_t type, const uint8_t *p, size_t n) {
  if ((type == pm::PC || type == pm::Local) && !n) {
    lastLink = millis(); setMode(type); return;
  }
  if (type == pm::Clear && !n) { closeCursor(); releaseLocal(); return; }
  if (mode == pm::PC) {
    if (type == pm::Config) config(p, n);
    else if (type == pm::Touch && n == 6 && p[0] <= 2 && pm::u16(p + 2) <= axisMax && pm::u16(p + 4) <= axisMax) {
      // The PC already sends natural-orientation coordinates.
      touch.setRotation(0);
      touch.event(p[0], p[1], pm::u16(p + 2), pm::u16(p + 4));
    }
  } else if (mode == pm::Local && hasProfile) {
    if (type == pm::Keyboard && n == sizeof(keys)) {
      ++keyboardPackets;
      bool wasToggle = keyDown(profile.motion.toggle), wasHome = keyDown(0x4A);
      memcpy(keys, p, sizeof(keys));
      bool resumeWithHome = profile.motion.toggle == 0x4D && paused && !wasHome && keyDown(0x4A);
      for (uint8_t i = 0; resumeWithHome && i < profile.count; ++i)
        if (profile.actions[i].key == 0x4A && (profile.cursorRules[i] & mapping::HideCursor))
          resumeWithHome = false;
      if ((!wasToggle && keyDown(profile.motion.toggle)) || resumeWithHome) {
        setPaused(!paused);
        return;
      }
      if (!keyArmed && !memcmp(keys, "\0\0\0\0\0\0\0", sizeof(keys))) keyArmed = true;
      if (touch.recover() && !updateButtons() && !paused) updateJoystick();
    } else if (type == pm::Mouse && n == 5) {
      ++mousePackets;
      mouseButtons = p[0];
      if (!mouseArmed && !mouseButtons) mouseArmed = true;
      if (paused) {
        if (touch.recover() && updateButtons()) return;
        bool cursorLeft = mouseButtons & 1;
        for (uint8_t i = 0; cursorLeft && i < profile.count; ++i)
          if (profile.actions[i].key == 0xB0 && (profile.cursorRules[i] & mapping::HideCursor)) cursorLeft = false;
        if (cursorRequested)
          updateCursorInput(int16_t(pm::u16(p + 1)), int16_t(pm::u16(p + 3)), cursorLeft);
      } else if (!paused && mouseArmed && touch.recover()) {
        const int16_t dx = int16_t(pm::u16(p + 1)), dy = int16_t(pm::u16(p + 3));
        if (mouseDragHeld()) {
          pending = {};
          if (dx || dy) moveDragTouches(dx, dy);
        } else if (dx || dy) {
          // Periodic mouse state and button-only packets do not extend a drag.
          uint32_t now = millis();
          if (!cameraInputActive || now - lastCameraMotion >= cameraIdleMs) {
            cameraIdleMs = profile.motion.cameraIdle.sample();
            cameraInputActive = true;
          }
          lastCameraMotion = now;
          pending.x = constrain(pending.x + dx * profile.speedX * axisMax / profile.width, -float(axisMax), float(axisMax));
          pending.y = constrain(pending.y + dy * profile.speedY * axisMax / profile.height, -float(axisMax), float(axisMax));
        }
        updateButtons();
      }
    }
    else if (type == pm::Wheel && n == 1) {
      const int8_t delta = int8_t(p[0]);
      if (delta > 0) wheelUpUntil = millis() + WheelPulseMs;
      else if (delta < 0) wheelDownUntil = millis() + WheelPulseMs;
    }
  }
}

void setup() {
  Serial.begin(pm::PcBaud);
  pinMode(0, INPUT_PULLUP);
  boardUart.setRxBufferSize(2048);
  boardUart.begin(pm::LinkBaud, SERIAL_8N1, pm::Rx, pm::Tx);
  storage = profileStore.begin();
  if (storage) {
    uint8_t saved[pm::MaxSavedProfile];
    auto n = profileStore.load(saved);
    storedProfileBytes = n;
    if (n) hasProfile = decodeProfile(saved, n, profile);
    if (hasProfile) touch.setMoveIntervalMs(profile.touchIntervalMs);
  }
  hid.begin();
  USB.productName("USB Touchscreen");
  USB.firmwareVersion(0x0101);
  USB.begin();
}

void loop() {
  diagnosticReader.read(Serial, [](uint8_t type, const uint8_t *, size_t n) {
    if (type == 'D' && !n) reportStatus();
  });
  reader.read(boardUart, packet);
  configBluetooth.tick(saveProfile);
  if (mode && millis() - lastLink >= pm::Timeout) setMode(0);
  updateCursor();
  if (!touch.recover()) {
    if (mode == pm::Local) releaseLocal();
  } else if (mode == pm::Local && hasProfile) {
    if (!updateButtons() && !paused) {
      updateAutomation();
      updateDuplicateTaps();
      updateJoystick();
      if (mouseArmed) updateCamera();
    }
  }
  delay(1);
}
