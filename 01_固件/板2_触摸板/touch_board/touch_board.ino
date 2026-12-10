#include <Arduino.h>
#include <Preferences.h>
#include "WireLink.h"
#include "TouchHid.h"
#include "ConfigBluetooth.h"
#include "JoystickMotion.h"

USBHID hid;
TouchHid touch(hid);
HardwareSerial &boardUart = Serial1;
pm::Reader reader;
pm::Reader diagnosticReader;
Preferences prefs;
constexpr uint16_t axisMax = 32767;
constexpr uint32_t cameraIdleMs = 80;
constexpr uint8_t headerSize = 27;
constexpr uint8_t maxActions = (pm::Max - headerSize) / 7;
struct Point { float x, y; };
struct Binding { uint8_t key; uint16_t x, y, radius; };
struct Profile {
  uint8_t rotation, directions[4], count;
  uint16_t width, height;
  float speedX, speedY, radius;
  uint8_t sprintKey;
  float sprintExtra;
  Point center, low, high, cameraStartLow, cameraStartHigh;
  Binding actions[maxActions];
};
Profile profile;
uint8_t mode = 0;
uint32_t lastLink = 0;
bool hasProfile = false, storage = false;
bool paused = false, keyArmed = false, mouseArmed = false;
bool joystick = false, joyReleasePending = false, camera = false;
JoystickMotion joyMotion;
uint8_t keys[7] = {}, mouseButtons = 0;
uint8_t states[maxActions] = {};
bool duplicateHeld[maxActions] = {};
uint8_t tapQueue[maxActions] = {}, tapCount = 0;
uint32_t tapNextAt = 0;
Point joyPoint = {}, viewPoint = {}, pending = {};
uint32_t keyboardPackets = 0, mousePackets = 0;
uint32_t lastCameraMotion = 0, cameraIdleReleases = 0;
constexpr uint8_t cursorId = 3;
constexpr uint32_t cursorWaitMs = 30000;
bool cursorRequested = false, cursorDown = false, cursorArmed = false, cursorDirty = false;
bool cursorConnectedWhileMapping = false;
uint32_t cursorStarted = 0, cursorSentAt = 0;
Point cursorPoint = {};
ConfigBluetooth::Screen cursorGeometry = {};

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
}

bool decodeProfile(const uint8_t *p, size_t n, Profile &out) {
  if (n < headerSize || p[0] < 1 || p[0] > 8 || p[1] > 3) return false;
  const bool modern = p[0] >= 5;
  const bool hasRadius = p[0] >= 3;
  const bool dual = p[0] % 2 == 0;
  const bool hasCameraStart = p[0] >= 7;
  const size_t baseHeader = headerSize + (dual ? 2 : 0) + (modern ? 3 : 0);
  const size_t header = baseHeader + (hasCameraStart ? pm::CameraStartBytes : 0);
  const size_t actionBytes = hasRadius ? 7 : 5;
  if (n > pm::Max + (hasCameraStart ? pm::CameraStartBytes : 0)) return false;
  if (n < header || p[header - 1] > maxActions || n != header + actionBytes * p[header - 1]) return false;
  uint16_t w = pm::u16(p + 2), h = pm::u16(p + 4), r = pm::u16(p + 14);
  uint16_t speedX = pm::u16(p + 24), speedY = dual ? pm::u16(p + 26) : speedX;
  if (!w || !h || !r || r > axisMax || speedX < 100 || speedX > 8000 || speedY < 100 || speedY > 8000) return false;
  for (int i : {10, 12, 16, 18, 20, 22}) if (pm::u16(p + i) > axisMax) return false;
  if (pm::u16(p + 16) >= pm::u16(p + 20) || pm::u16(p + 18) >= pm::u16(p + 22)) return false;
  for (size_t i = header; i < n; i += actionBytes) {
    if (!p[i] || pm::u16(p + i + 1) > axisMax || pm::u16(p + i + 3) > axisMax ||
        (hasRadius && pm::u16(p + i + 5) > axisMax)) return false;
  }
  out = {};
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
    out.actions[i] = {a[0], pm::u16(a + 1), pm::u16(a + 3), hasRadius ? pm::u16(a + 5) : uint16_t(0)};
  }
  return true;
}

void releaseLocal() {
  touch.release();
  joystick = joyReleasePending = camera = false;
  pending = {};
  memset(states, 0, sizeof(states));
  memset(duplicateHeld, 0, sizeof(duplicateHeld));
  tapCount = 0;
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

bool emit(uint8_t action, uint8_t id, Point p) {
  return touch.event(action, id, lroundf(constrain(p.x, 0.f, float(axisMax))),
                     lroundf(constrain(p.y, 0.f, float(axisMax))));
}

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
  if (!cursorGeometry.width || !configBluetooth.cursorScreen().width || !touch.recover()) return;
  Point next = {constrain(cursorPoint.x + dx * float(axisMax) / cursorGeometry.width, 0.f, float(axisMax)),
                constrain(cursorPoint.y + dy * float(axisMax) / cursorGeometry.height, 0.f, float(axisMax))};
  bool moved = next.x != cursorPoint.x || next.y != cursorPoint.y;
  if (moved) { cursorPoint = next; cursorDirty = true; }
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
  if (now - cursorSentAt >= (cursorDirty ? 16u : 200u)) {
    configBluetooth.notifyCursor(lroundf(cursorPoint.x), lroundf(cursorPoint.y), cursorDown, geometry.rotation, true);
    cursorDirty = false;
    cursorSentAt = now;
  }
}

bool duplicateAction(uint8_t index) {
  uint8_t count = 0;
  for (uint8_t i = 0; i < profile.count; ++i)
    if (profile.actions[i].key == profile.actions[index].key) ++count;
  return count > 1;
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

void updateDuplicateTaps() {
  if (!tapCount || int32_t(millis() - tapNextAt) < 0) return;
  const uint8_t index = tapQueue[0];
  auto &b = profile.actions[index];
  Point point = actionPoint(b);
  if (!emit(0, index + 4, point)) { tapNextAt = millis() + 1; return; }
  if (!emit(1, index + 4, point)) {
    touch.tryReleaseContact(index + 4);
    tapNextAt = millis() + 1;
    return;
  }
  for (uint8_t i = 1; i < tapCount; ++i) tapQueue[i - 1] = tapQueue[i];
  --tapCount;
  tapNextAt = millis() + 10;
}

void updateButtons() {
  bool down[maxActions] = {};
  for (uint8_t i = 0; i < profile.count; ++i) {
    auto &b = profile.actions[i];
    down[i] = b.key >= 0xB0 && b.key <= 0xB4
               ? mouseArmed && (mouseButtons & (1 << (b.key - 0xB0)))
               : keyArmed && keyDown(b.key);
    if (duplicateAction(i)) {
      if (down[i] && !duplicateHeld[i] && tapCount < maxActions) tapQueue[tapCount++] = i;
      duplicateHeld[i] = down[i];
      continue;
    }
    if (!down[i] && states[i]) {
      if (states[i] == 1) emit(1, i + 4, {float(b.x), float(b.y)});
      states[i] = 0;
    }
  }
  uint8_t count = 0;
  for (uint8_t i = 0; i < profile.count; ++i) count += states[i] == 1;
  for (uint8_t i = 0; i < profile.count; ++i) if (down[i] && !states[i]) {
    auto &b = profile.actions[i];
    Point point = actionPoint(b);
    states[i] = (count < 8 && emit(0, i + 4, point)) ? 1 : 2;
    count += states[i] == 1;
  }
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
  if (!joystick) {
    if (!emit(0, 1, profile.center)) return;
    joystick = true;
    joyPoint = profile.center;
    joyMotion.begin(now, random(24000));
  }
  joyMotion.aim({magnitude * dx, magnitude * dy}, now);
  if (!joyMotion.sampleDue(now)) return;
  const auto offset = joyMotion.position(now, sprint);
  const float radius = axisMax * profile.radius * min(profile.width, profile.height);
  Point next = {
    float(lroundf(constrain(profile.center.x + radius * offset.x / profile.width, 0.f, float(axisMax)))),
    float(lroundf(constrain(profile.center.y + radius * offset.y / profile.height, 0.f, float(axisMax))))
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
    emit(1, 2, viewPoint); camera = false;
    return;
  }
  Point next = {constrain(viewPoint.x + pending.x * portion, profile.low.x, profile.high.x),
                constrain(viewPoint.y + pending.y * portion, profile.low.y, profile.high.y)};
  if (!emit(2, 2, next)) { camera = false; pending = {}; return; }
  viewPoint = next;
  pending = {pending.x * (1 - portion), pending.y * (1 - portion)};
}

bool saveProfile(const uint8_t *p, size_t n) {
  Profile decoded;
  uint8_t ok = decodeProfile(p, n, decoded) && storage;
  if (ok) {
    uint8_t current[pm::MaxSavedProfile];
    size_t len = prefs.getBytesLength("profile");
    if (len != n || prefs.getBytes("profile", current, n) != n || memcmp(current, p, n))
      ok = prefs.putBytes("profile", p, n) == n;
  }
  if (ok) {
    closeCursor();
    releaseLocal(); profile = decoded; hasProfile = true;
    if (mode == pm::Local) touch.setRotation(profile.rotation);
  }
  return ok;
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
      bool wasEnd = keyDown(0x4D), wasHome = keyDown(0x4A);
      memcpy(keys, p, sizeof(keys));
      if ((!wasEnd && keyDown(0x4D)) || (paused && !wasHome && keyDown(0x4A))) {
        setPaused(!paused);
      }
      if (!keyArmed && !memcmp(keys, "\0\0\0\0\0\0\0", sizeof(keys))) keyArmed = true;
      if (!paused && touch.recover()) { updateJoystick(); updateButtons(); }
    } else if (type == pm::Mouse && n == 5) {
      ++mousePackets;
      mouseButtons = p[0];
      if (!mouseArmed && !mouseButtons) mouseArmed = true;
      if (paused && cursorRequested) {
        updateCursorInput(int16_t(pm::u16(p + 1)), int16_t(pm::u16(p + 3)), mouseButtons & 1);
      } else if (!paused && mouseArmed && touch.recover()) {
        const int16_t dx = int16_t(pm::u16(p + 1)), dy = int16_t(pm::u16(p + 3));
        // Periodic mouse state and button-only packets do not extend a drag.
        if (dx || dy) {
          lastCameraMotion = millis();
          pending.x = constrain(pending.x + dx * profile.speedX * axisMax / profile.width, -float(axisMax), float(axisMax));
          pending.y = constrain(pending.y + dy * profile.speedY * axisMax / profile.height, -float(axisMax), float(axisMax));
        }
        updateButtons();
      }
    }
  }
}

void setup() {
  Serial.begin(pm::PcBaud);
  pinMode(0, INPUT_PULLUP);
  boardUart.setRxBufferSize(2048);
  boardUart.begin(pm::LinkBaud, SERIAL_8N1, pm::Rx, pm::Tx);
  storage = prefs.begin("phone-mirror");
  if (storage) {
    uint8_t saved[pm::MaxSavedProfile];
    auto n = prefs.getBytesLength("profile");
    if (n && n <= sizeof(saved) && prefs.getBytes("profile", saved, n) == n)
      hasProfile = decodeProfile(saved, n, profile);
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
  } else if (mode == pm::Local && hasProfile && !paused) {
    updateDuplicateTaps();
    updateJoystick();
    if (mouseArmed) updateCamera();
  }
  delay(1);
}
