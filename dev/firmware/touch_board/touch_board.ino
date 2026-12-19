#include <Arduino.h>
#include <USBVendor.h>
#include "WireLink.h"
#include "TouchManager.h"
#include "UsbIdentity.h"
#include "ConfigBluetooth.h"
#include "CursorUsb.h"
#include "JoystickMotion.h"
#include "ProfileStore.h"

USBHID hid;
TouchHid touch(hid);
// Construction registers the descriptor. CursorUsb owns the TinyUSB FIFO
// directly, so do not allocate USBVendor's separate receive queue.
USBVendor cursorPort;
CursorUsb cursorUsb;
TouchManager contacts(touch);
HardwareSerial &boardUart = Serial1;
pm::Reader reader;
pm::Reader diagnosticReader;
ProfileStore profileStore;
uint32_t activeUsbPair = 0;
constexpr uint16_t axisMax = 32767;
constexpr uint16_t unplacedAxis = 0xffff;
constexpr uint8_t headerSize = 27;
constexpr uint8_t maxActions = (pm::Max - headerSize) / 7;
struct Point { float x, y; };
struct Binding {
  uint8_t key;
  uint16_t x, y, radius;
  bool repeatedTouch;
  mapping::Interval tapGap{10, 10};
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
bool joystick = false, camera = false;
TouchOwner joyOwner, viewOwner, cursorOwner, tapOwner, actionOwners[maxActions];
struct RemoteContact {
  TouchOwner owner;
  uint16_t x, y;
  uint8_t id;
  bool down;
};
RemoteContact remoteContacts[64] = {};
JoystickMotion joyMotion;
uint8_t keys[7] = {}, mouseButtons = 0;
bool actionDown[maxActions] = {};
bool duplicateHeld[maxActions] = {};
bool automationHeld[maxActions] = {};
bool cursorRuleHeld[maxActions] = {};
bool cursorSwitchPending = false, tapDown = false;
struct PendingTap {
  uint32_t due;
  uint8_t index;
  bool blocked;
};
PendingTap tapQueue[maxActions] = {};
uint8_t tapCount = 0, activeTap = 0;
constexpr uint32_t TapLifetimeMs = 1000, MacroWaitMs = 1000;
uint32_t tapOverflow = 0, tapExpired = 0, macroExpired = 0;
uint32_t tapReleasedAt = 0;
bool tapCooldown = false;
constexpr uint8_t automationId = 64;
constexpr uint8_t queuedTapId = 65;
struct Automation {
  uint32_t nextAt;
  uint8_t step;
  bool running, down;
};
Automation automation[maxActions] = {};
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
constexpr uint32_t cursorWaitMs = 5000;
bool cursorRequested = false, cursorDown = false, cursorArmed = false, cursorDirty = false;
uint32_t cursorStarted = 0, cursorSentAt = 0;
Point cursorPoint = {};
CursorUsb::Screen cursorGeometry = {};
uint32_t cursorMoves = 0, cursorSends = 0, cursorDeferrals = 0;

bool uniqueAction(const Profile &value, uint8_t index) {
  for (uint8_t i = 0; i < value.count; ++i)
    if (i != index && value.actions[i].key == value.actions[index].key) return false;
  return true;
}

bool decodeOptions(const uint8_t *p, size_t n, Profile &out, bool hasHoldOptions, bool hasExtraOptions, bool hasTapGaps) {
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
  // v19/20 append one record per customized key, independent of cursor rules.
  if (hasTapGaps) {
    if (offset >= n) return false;
    const uint8_t count = p[offset++];
    if (!count || count > out.count / 2 || n - offset != size_t(count) * 5) return false;
    for (uint8_t i = 0; i < count; ++i, offset += 5) {
      const uint8_t key = p[offset];
      mapping::Interval gap{pm::u16(p + offset + 1), pm::u16(p + offset + 3)};
      if (!mapping::valid(gap, 10, 5000)) return false;
      for (uint8_t j = 0; j < i; ++j) if (p[offset - 5 * (j+1)] == key) return false;
      bool found = false;
      for (uint8_t j = 0; j < out.count; ++j) {
        auto &b = out.actions[j];
        if (b.key == key && b.repeatedTouch) { b.tapGap = gap; found = true; }
      }
      if (!found) return false;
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
  contacts.printStatus();
  Serial.printf("PM2 PENDING tap_overflow=%lu tap_expired=%lu macro_expired=%lu\n",
                (unsigned long)tapOverflow, (unsigned long)tapExpired, (unsigned long)macroExpired);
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
                unsigned(!paused && cursorUsb.screen().width));
  cursorUsb.printStatus();
  Serial.printf("PM2 USB vid=%04X pid=%04X\n", unsigned(activeUsbPair >> 16), unsigned(activeUsbPair & 0xffff));
  Serial.printf("PM2 OPTIONS build=1.5.3-touch-trace joy_start=%u idle=%u-%u touch_ms=%u toggle=%u cursor_moves=%lu cursor_sent=%lu cursor_deferred=%lu\n",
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
  if (n < headerSize || p[0] < 1 || p[0] > 20 || p[1] > 3) return false;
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
  if (!decodeOptions(p + baseEnd, n - baseEnd, out, p[0] >= 13, p[0] >= 17, p[0] >= 19)) return false;
  if (!out.motion.cameraBounds) {
    out.low = {0, 0};
    out.high = {float(axisMax), float(axisMax)};
  }
  return true;
}

void releaseLocal() {
  contacts.reset();
  joyOwner = viewOwner = cursorOwner = tapOwner = {};
  cursorDown = cursorArmed = joystick = camera = false;
  for (auto &owner : actionOwners) owner = {};
  for (auto &remote : remoteContacts) remote = {};
  pending = {};
  cameraInputActive = false;
  memset(actionDown, 0, sizeof(actionDown));
  memset(duplicateHeld, 0, sizeof(duplicateHeld));
  memset(automationHeld, 0, sizeof(automationHeld));
  memset(cursorRuleHeld, 0, sizeof(cursorRuleHeld));
  cursorSwitchPending = tapDown = false;
  for (auto &a : automation) a = {};
  tapCount = 0;
  tapCooldown = false;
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
  if (!paused) return;
  paused = false;
  resetCursorInput();
  cursorUsb.invalidate();
  cursorDirty = true;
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

uint16_t coord(float value) { return lroundf(constrain(value, 0.f, float(axisMax))); }
bool pressPoint(TouchOwner &owner, OwnerType type, uint8_t index, uint8_t id, Point p) {
  return contacts.press(owner, type, index, id, coord(p.x), coord(p.y));
}
bool movePoint(const TouchOwner &owner, Point p) {
  return contacts.move(owner, coord(p.x), coord(p.y));
}

void setPaused(bool value) {
  if (!value) { closeCursor(); return; }
  resetCursorInput();
  paused = cursorRequested = cursorDirty = true;
  cursorUsb.invalidate();
  cursorStarted = millis();
  cursorPoint = {axisMax / 2.0f, axisMax / 2.0f};
}

void updateCursorInput(int16_t dx, int16_t dy, bool left) {
  if (!cursorGeometry.width || !cursorUsb.ready()) return;
  Point next = {constrain(cursorPoint.x + dx * float(axisMax) / cursorGeometry.width, 0.f, float(axisMax)),
                constrain(cursorPoint.y + dy * float(axisMax) / cursorGeometry.height, 0.f, float(axisMax))};
  bool moved = next.x != cursorPoint.x || next.y != cursorPoint.y;
  if (moved) { cursorPoint = next; cursorDirty = true; ++cursorMoves; }
  // A button held while switching modes must be released before the first click.
  if (!cursorArmed) { cursorArmed = !left; return; }
  if (cursorDown && moved) movePoint(cursorOwner, cursorPoint);
  if (left && !cursorDown) {
    cursorDown = pressPoint(cursorOwner, OwnerType::Cursor, 0, cursorId, cursorPoint);
    if (cursorDown) cursorDirty = true;
  } else if (!left && cursorOwner) {
    contacts.finish(cursorOwner);
    cursorDown = false;
    cursorDirty = true;
  }
}

void updateCursor() {
  bool received = cursorUsb.tick();
  auto geometry = cursorUsb.screen();
  uint32_t now = millis();
  if (!geometry.width) {
    if (cursorRequested && (cursorGeometry.width || now - cursorStarted >= cursorWaitMs)) {
      setPaused(false);
    }
    return;
  }
  if (!cursorRequested) {
    if (received || cursorDirty)
      cursorDirty = !cursorUsb.send(0, 0, false, geometry.rotation, false);
    return;
  }
  if (!cursorUsb.ready() && (cursorOwner || cursorArmed)) {
    contacts.finish(cursorOwner);
    cursorDown = cursorArmed = false;
    cursorDirty = true;
  }
  if (geometry.width != cursorGeometry.width || geometry.height != cursorGeometry.height ||
      geometry.rotation != cursorGeometry.rotation) {
    contacts.finish(cursorOwner);
    cursorDown = cursorArmed = false;
    cursorGeometry = geometry;
    cursorUsb.invalidate();
    touch.setRotation(geometry.rotation);
    cursorDirty = true;
  }
  if (now - cursorSentAt >= (cursorDirty ? 8u : 200u)) {
    if (cursorUsb.send(lroundf(cursorPoint.x), lroundf(cursorPoint.y), cursorDown, geometry.rotation, true)) {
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
    if (profile.rules[i].type != mapping::MouseDrag || !actionDown[i]) continue;
    Point next = {
      constrain(dragPoint[i].x + dx * profile.speedX * axisMax / profile.width, 0.f, float(axisMax)),
      constrain(dragPoint[i].y + dy * profile.speedY * axisMax / profile.height, 0.f, float(axisMax))
    };
    if ((next.x != dragPoint[i].x || next.y != dragPoint[i].y) &&
        movePoint(actionOwners[i], next))
      dragPoint[i] = next;
  }
}

void stepAutomation(uint8_t index) {
  auto &a = automation[index];
  auto &owner = actionOwners[index];
  const auto &rule = profile.rules[index];
  const bool repeat = rule.type == mapping::Repeat;
  const uint32_t now = millis();
  if (int32_t(now - a.nextAt) < 0) return;
  if (a.down) {
    contacts.finish(owner);
    a.down = false;
    if (!repeat && ++a.step == rule.count) a.running = false;
    else a.nextAt = now + rule.gap.sample();
    return;
  }
  if (!repeat && now - a.nextAt >= MacroWaitMs) {
    contacts.finish(owner);
    a = {};
    ++macroExpired;
    return;
  }
  const auto &target = profile.actions[repeat ? index : rule.steps[a.step]];
  if (!owner) dragPoint[index] = actionPoint(target);
  a.down = pressPoint(owner, repeat ? OwnerType::Repeat : OwnerType::Macro,
                      index, automationId, dragPoint[index]);
  if (a.down) a.nextAt = now + 14;
}

void updateAutomation() {
  for (uint8_t i = 0; i < profile.count; ++i)
    if (automation[i].running) stepAutomation(i);
}

void enqueueTap(uint8_t index) {
  if (tapCount >= maxActions) { ++tapOverflow; return; }
  bool blocked = false;
  for (uint8_t i = 0; i < tapCount; ++i)
    if (profile.actions[tapQueue[i].index].key == profile.actions[index].key) { blocked = true; break; }
  tapQueue[tapCount++] = {uint32_t(millis()), index, blocked};
}

void updateDuplicateTaps() {
  const uint32_t now = millis();
  if (tapCooldown && now - tapReleasedAt >= 10) tapCooldown = false;
  if (!tapCount || tapCooldown) return;
  // Pin a request once it owns a queue ticket. Before then, other keys
  // can use ID 65 while this key is waiting for its configured interval.
  if (!tapOwner && !tapDown) {
    activeTap = 0;
    while (activeTap < tapCount && (tapQueue[activeTap].blocked ||
           int32_t(now - tapQueue[activeTap].due) < 0)) ++activeTap;
    if (activeTap == tapCount) return;
  }
  const uint8_t index = tapQueue[activeTap].index;
  const auto &binding = profile.actions[index];
  const bool wheel = binding.key == 0xB5 || binding.key == 0xB6;
  if (!tapDown && now - tapQueue[activeTap].due < (wheel ? WheelPulseMs : TapLifetimeMs)) {
    if (!tapOwner) dragPoint[index] = actionPoint(binding);
    tapDown = pressPoint(tapOwner, OwnerType::Tap, index, queuedTapId, dragPoint[index]);
    return;
  }
  if (tapDown && tapOwner && !touch.tapHeldEnough()) return;
  if (tapOwner) contacts.finish(tapOwner);
  // Keep this queue entry pinned until the USB endpoint completes its UP.
  if (tapDown && touch.tapOutstanding()) return;
  if (!tapDown) ++tapExpired;
  tapReleasedAt = now;
  tapCooldown = tapDown;
  // Keep the original expiry of a later key press. If the first tap of
  // a sequence expires, discard the rest of that sequence as well.
  bool scheduled = false;
  uint8_t write = activeTap;
  for (uint8_t i = activeTap + 1; i < tapCount; ++i) {
    auto &next = tapQueue[i];
    if (!scheduled && profile.actions[next.index].key == binding.key) {
      // Placement indices increase within a single press.
      if (next.index > index) {
        if (!tapDown) { ++tapExpired; continue; }
        next.due = now + binding.tapGap.sample();
      }
      next.blocked = false;
      scheduled = true;
    }
    tapQueue[write++] = next;
  }
  tapDown = false;
  tapCount = write;
}

bool updateButtons() {
  bool down[maxActions] = {};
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
      if (pressed && !duplicateHeld[i]) enqueueTap(i);
      duplicateHeld[i] = pressed;
      continue;
    }
    if (type == mapping::Repeat || type == mapping::Macro) {
      if (!pressed && type == mapping::Repeat && automation[i].running) {
        contacts.finish(actionOwners[i]);
        automation[i] = {};
      } else if (pressed && !automationHeld[i] && !automation[i].running) {
        automation[i] = {uint32_t(millis()), 0, true, false};
      }
      automationHeld[i] = pressed;
      continue;
    }
    if (!b.placed()) continue;
    down[i] = pressed;
    if (!down[i] && actionOwners[i]) {
      contacts.finish(actionOwners[i]);
      actionDown[i] = false;
    }
  }
  if (releasedHideCount) {
    // Switching modes clears queued touches, so add the taps after resuming.
    setPaused(false);
    for (uint8_t i = 0; i < profile.count; ++i) {
      const auto &b = profile.actions[i];
      if (b.placed() && memchr(releasedHideKeys, b.key, releasedHideCount)) enqueueTap(i);
    }
    return true;
  }
  if (cursorSwitchPending && !tapCount) {
    setPaused(!paused);
    return true;
  }
  for (uint8_t i = 0; i < profile.count; ++i) if (down[i] && !actionDown[i]) {
    if (!actionOwners[i]) dragPoint[i] = actionPoint(profile.actions[i]);
    const auto type = profile.rules[i].type == mapping::MouseDrag ? OwnerType::MouseDrag : OwnerType::Button;
    actionDown[i] = pressPoint(actionOwners[i], type, i, i + 4, dragPoint[i]);
  }
  return false;
}

void updateJoystick() {
  bool directions[4];
  bool any = false;
  for (int i = 0; i < 4; ++i) any |= directions[i] = keyArmed && keyDown(profile.directions[i]);
  if (!any) {
    contacts.finish(joyOwner);
    joystick = false;
    return;
  }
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
  if (!joyOwner) {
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
  }
  if (!joystick) {
    if (!pressPoint(joyOwner, OwnerType::Joystick, 0, 1, joyPoint)) return;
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
    if (movePoint(joyOwner, next)) joyPoint = next;
  }
}

void updateCamera() {
  if (uint32_t(millis() - lastCameraMotion) >= cameraIdleMs) {
    pending = {};
    contacts.finish(viewOwner);
    if (camera) ++cameraIdleReleases;
    camera = cameraInputActive = false;
    return;
  }
  if (fabsf(pending.x) < 0.5f * axisMax / profile.width && fabsf(pending.y) < 0.5f * axisMax / profile.height) return;
  if (!viewOwner) {
    viewPoint = profile.cameraStartLow;
    if (profile.cameraStartHigh.x > viewPoint.x) {
      const float x = (random(1000000) + .5f) * .000001f;
      const float y = (random(1000000) + .5f) * .000001f;
      viewPoint.x += (profile.cameraStartHigh.x - viewPoint.x) * x;
      viewPoint.y += (profile.cameraStartHigh.y - viewPoint.y) * y;
    }
  }
  if (!camera) {
    camera = pressPoint(viewOwner, OwnerType::Camera, 0, 2, viewPoint);
    return;
  }
  float tx = pending.x ? ((pending.x > 0 ? profile.high.x : profile.low.x) - viewPoint.x) / pending.x : 1;
  float ty = pending.y ? ((pending.y > 0 ? profile.high.y : profile.low.y) - viewPoint.y) / pending.y : 1;
  float portion = min(1.f, min(tx, ty));
  if (portion < 0.00001f) {
    contacts.finish(viewOwner);
    camera = false;
    return;
  }
  Point next = {constrain(viewPoint.x + pending.x * portion, profile.low.x, profile.high.x),
                constrain(viewPoint.y + pending.y * portion, profile.low.y, profile.high.y)};
  if (!movePoint(viewOwner, next)) return;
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

bool saveBluetoothConfig(const uint8_t *p, size_t n) {
  if (n == usbIdentity::commandSize) return usbIdentity::save(p, n);
  return saveProfile(p, n);
}

void config(const uint8_t *p, size_t n) {
  uint8_t ok = saveProfile(p, n);
  pm::send(boardUart, pm::Ack, &ok, 1);
}

void startRemote(RemoteContact &r) {
  r.down = contacts.press(r.owner, OwnerType::Remote, r.id, r.id, r.x, r.y, 0);
}

void remoteEvent(uint8_t action, uint8_t id, uint16_t x, uint16_t y) {
  RemoteContact *empty = nullptr;
  for (auto &r : remoteContacts) {
    if (!r.owner) { if (!empty) empty = &r; continue; }
    if (r.id != id) continue;
    if (action == 1) {
      contacts.finish(r.owner);
      r = {};
    } else if (action == 2) {
      if (r.down) contacts.move(r.owner, x, y);
      else { r.x = x; r.y = y; }
    }
    return; // Repeated DOWN is idempotent, even while waiting.
  }
  if (action == 0 && empty) {
    *empty = {{}, x, y, id, false};
    startRemote(*empty);
  }
}

bool serviceContacts() {
  if (contacts.poll()) return true;
  if (mode) releaseLocal();
  return false;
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
      if (serviceContacts()) remoteEvent(p[0], p[1], pm::u16(p + 2), pm::u16(p + 4));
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
      if (serviceContacts() && !updateButtons() && !paused) updateJoystick();
    } else if (type == pm::Mouse && n == 5) {
      ++mousePackets;
      mouseButtons = p[0];
      if (!mouseArmed && !mouseButtons) mouseArmed = true;
      if (paused) {
        if (!serviceContacts() || updateButtons()) return;
        bool cursorLeft = mouseButtons & 1;
        for (uint8_t i = 0; cursorLeft && i < profile.count; ++i)
          if (profile.actions[i].key == 0xB0 && (profile.cursorRules[i] & mapping::HideCursor)) cursorLeft = false;
        if (cursorRequested)
          updateCursorInput(int16_t(pm::u16(p + 1)), int16_t(pm::u16(p + 3)), cursorLeft);
      } else if (!paused && mouseArmed && serviceContacts()) {
        const int16_t dx = int16_t(pm::u16(p + 1)), dy = int16_t(pm::u16(p + 3));
        if ((dx || dy) && touch.trace.recording())
          touch.trace.mouse(uint32_t(esp_timer_get_time()), dx, dy, mouseButtons);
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

// Some N16R8 boards wire the onboard WS2812 to GPIO48, others to GPIO38.
// This firmware does not use either pin; send one black frame and hold both
// data lines low so the LED stays off after power-up.
void clearOnboardRgb() {
  rgbLedWrite(48, 0, 0, 0);
  rgbLedWrite(38, 0, 0, 0);
  pinMode(48, OUTPUT);
  digitalWrite(48, LOW);
  pinMode(38, OUTPUT);
  digitalWrite(38, LOW);
}

void setup() {
  clearOnboardRgb();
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
  activeUsbPair = usbIdentity::load();
  USB.VID(uint16_t(activeUsbPair >> 16));
  USB.PID(uint16_t(activeUsbPair));
  hid.begin();
  USB.productName("USB Touchscreen");
  USB.firmwareVersion(0x0153);
  USB.begin();
}

void loop() {
  diagnosticReader.read(Serial, [](uint8_t type, const uint8_t *, size_t n) {
    if (type == 'D' && !n) reportStatus();
    else if (!n) touch.trace.command(type, Serial);
  });
  touch.trace.exportNext(Serial);
  reader.read(boardUart, packet);
  configBluetooth.tick(saveBluetoothConfig);
  if (mode && millis() - lastLink >= pm::Timeout) setMode(0);
  updateCursor();
  if (!serviceContacts()) {
    delay(1);
    return;
  }
  if (mode == pm::PC) {
    for (auto &r : remoteContacts) if (r.owner && !r.down) startRemote(r);
  } else if (mode == pm::Local && hasProfile) {
    if (!updateButtons() && !paused) {
      updateAutomation();
      updateDuplicateTaps();
      updateJoystick();
      if (mouseArmed) updateCamera();
    } else if (paused && cursorRequested && cursorArmed && cursorOwner && !cursorDown) {
      updateCursorInput(0, 0, mouseButtons & 1);
    }
  }
  delay(1);
}
