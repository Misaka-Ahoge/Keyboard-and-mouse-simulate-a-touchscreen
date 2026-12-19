#pragma once
#include <Arduino.h>
#include <USB.h>
#include <USBHID.h>
#include <tusb.h>
#include <esp_timer.h>
#include "TouchFrames.h"
#include "TouchTrace.h"

enum class OwnerType : uint8_t { None, Joystick, Camera, Cursor, Button, MouseDrag, Repeat, Macro, Tap, Remote };

class TouchHid : public USBHIDDevice {
  friend class TouchManager;
  static constexpr uint8_t Report = 1, Feature = 2;
  static constexpr uint16_t Limit = 32767;
  static constexpr uint8_t VirtualPressure = 128, VirtualContactSize = 16;
  static_assert(TouchFrame::ContactsPerReport == 5 && TouchFrame::ReportBytes == 48);
#define PM_FINGER \
  0x05,0x0d,0x09,0x22,0xa1,0x02, \
  0x09,0x42,0x15,0,0x25,1,0x75,1,0x95,1,0x81,2, \
  0x75,7,0x95,1,0x81,3, \
  0x09,0x51,0x15,0,0x26,0xff,0,0x75,8,0x95,1,0x81,2, \
  0x05,1,0x09,0x30,0x09,0x31,0x15,0,0x26,0xff,0x7f,0x75,16,0x95,2,0x81,2, \
  0x05,0x0d,0x09,0x30,0x09,0x48,0x09,0x49,0x26,0xff,0,0x75,8,0x95,3,0x81,2,0xc0
  static constexpr uint8_t descriptor[] = {
    0x05,0x0d,0x09,4,0xa1,1,0x85,Report,
    PM_FINGER, PM_FINGER, PM_FINGER, PM_FINGER, PM_FINGER,
    // Scan time in 100-microsecond units. Restore the globals for contact count.
    0x05,0x0d,0xa4,0x09,0x56,0x15,0,0x27,0xff,0xff,0,0,
    0x55,0x0c,0x66,0x01,0x10,0x75,16,0x95,1,0x81,2,0xb4,
    0x09,0x54,0x15,0,0x25,TouchFrame::MaxContacts,0x75,8,0x95,1,0x81,2,
    0x85,Feature,0x09,0x55,0xb1,2,0xc0
  };
#undef PM_FINGER
  USBHID &hid;
  // Owner IDs stay internal. A finger keeps its physical HID ID (array
  // index) until UP, even if other fingers are added or removed.
  struct Point { uint16_t x, y, actionKey; uint8_t logicalId, rotation; bool used; } active[TouchFrame::MaxContacts] = {};
  static_assert(TouchFrame::MaxContacts <= 16);
  static constexpr uint32_t ReuseMs = 50, ActionGapMs = 5;
  static constexpr uint32_t CameraGapMs = 15, TapHoldMs = 10;
  static_assert(ReuseMs >= CameraGapMs && CameraGapMs >= ActionGapMs);
  uint16_t queuedUp = 0, inFlightUp = 0, inFlightDown = 0, cooling = 0, recentDown = 0;
  uint64_t releasedAt[TouchFrame::MaxContacts] = {}, pressedAt[TouchFrame::MaxContacts] = {};
  uint32_t reuseWaits = 0;
  uint8_t nextId = 0;
  bool needsClear = false;
  TouchFrames frames;
  uint32_t sent = 0, full = 0, merged = 0;
  uint8_t rotation = 0;
  uint16_t moveIntervalMs = 1;
  uint32_t lastMoveAt = 0;
  bool movePending = false;
  // Gate admission instead of blocking a queued camera frame. Other fingers
  // can keep moving and a stale camera request can still time out.
  bool cameraMustWait(uint64_t now) const {
    for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
      const uint16_t bit = 1u << i;
      if (!((queuedUp | cooling) & bit)) continue;
      switch (OwnerType(active[i].actionKey >> 8)) {
        case OwnerType::Button: case OwnerType::MouseDrag: case OwnerType::Repeat:
        case OwnerType::Macro: case OwnerType::Tap:
          if ((queuedUp & bit) || now - releasedAt[i] < CameraGapMs * 1000u) return true;
          break;
        default: break;
      }
    }
    return false;
  }
  bool gapPending(const TouchFrame &frame, uint64_t now) {
    // MOVE, continuations and release-all must not wait for a new gap.
    if (!frame.actionKey) return false;
    const uint16_t opposite = frame.pressed ? cooling : recentDown;
    if (!opposite) return false;
    for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
      if (!(opposite & (1u << i)) || active[i].actionKey == frame.actionKey) continue;
      const uint64_t at = frame.pressed ? releasedAt[i] : pressedAt[i];
      if (now - at < ActionGapMs * 1000u) return true;
    }
    return false;
  }
  void pump() {
    if ((!frames.size() && !inFlightUp && !inFlightDown) || !hid.ready()) return;
    const uint64_t now = esp_timer_get_time();
    // Endpoint ready again after the LAST packet of a frame. Time in the
    // software queue or waiting on USB must not consume the reuse delay.
    if (inFlightUp || inFlightDown) {
      for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
        if (inFlightUp & (1u << i)) releasedAt[i] = now;
        if (inFlightDown & (1u << i)) pressedAt[i] = now;
      }
      cooling |= inFlightUp;
      recentDown |= inFlightDown;
      queuedUp &= ~inFlightUp;
      inFlightUp = inFlightDown = 0;
    }
    if (!frames.size()) return;
    const auto &frame = frames.frontFrame();
    if (frames.starting() && gapPending(frame, now)) return;
    if (tud_hid_n_report(0, Report, frames.front(uint16_t(now / 100)), TouchFrame::ReportBytes)) {
      if (frames.advance()) {
        if (trace.recording()) {
          trace.frame(uint32_t(now), frame, active);
        }
        inFlightUp = frame.released;
        inFlightDown = frame.pressed;
      }
      ++sent;
    }
  }
  int freeId(uint8_t reserved) {
    const uint64_t now = esp_timer_get_time();
    int first = -1;
    uint8_t available = 0;
    for (uint8_t n = 0; n < TouchFrame::MaxContacts; ++n) {
      const uint8_t i = (nextId + n) % TouchFrame::MaxContacts;
      const uint16_t bit = 1u << i;
      if (active[i].used || (queuedUp & bit)) continue;
      if (cooling & bit) {
        if (now - releasedAt[i] < ReuseMs * 1000u) continue;
        cooling &= ~bit;
        recentDown &= ~bit;
      }
      if (first < 0) first = i;
      if (++available > reserved) return first;
    }
    ++reuseWaits;
    return -1;
  }
  void point(uint8_t *out, const Point &p, uint8_t id, bool down) {
    uint16_t x = p.x, y = p.y;
    // Inverse of Android's natural-to-display rotation; calibrate with --rotation.
    switch (p.rotation) {
      case 1: x = Limit - p.y; y = p.x; break;
      case 2: x = Limit - p.x; y = Limit - p.y; break;
      case 3: x = p.y; y = Limit - p.x; break;
    }
    out[0] = down; out[1] = id;
    pm::put16(out + 2, x); pm::put16(out + 4, y);
    out[6] = down ? VirtualPressure : 0;
    out[7] = out[8] = down ? VirtualContactSize : 0;
  }
  bool send(const Point *up = nullptr, bool clear = false, bool move = false, uint16_t pressed = 0) {
    pump();
    TouchFrame frame;
    for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
      const auto &p = active[i];
      if (!p.used) continue;
      const bool lifting = clear || &p == up;
      point(frame.addContact(), p, i, !lifting);
      if (lifting) frame.released |= 1u << i;
      if (!clear && (lifting || (pressed & (1u << i)))) frame.actionKey = p.actionKey;
    }
    frame.pressed = pressed;
    // Preserve down/up boundaries. Consecutive movement snapshots can share
    // the newest queued frame while the USB endpoint is occupied.
    if (!frames.push(frame, move)) { ++full; return false; }
    queuedUp |= frame.released;
    pump();
    return true;
  }
public:
  TouchTrace trace;
  // Only one queued tap can be in progress. Its UP is requested by the
  // scheduler after the completed DOWN, never parked in front of other MOVEs.
  bool tapHeldEnough() const {
    for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
      if (active[i].used && OwnerType(active[i].actionKey >> 8) == OwnerType::Tap)
        return (recentDown & (1u << i)) && uint64_t(esp_timer_get_time()) - pressedAt[i] >= TapHoldMs * 1000u;
    }
    return false;
  }
  bool tapOutstanding() const {
    for (uint8_t i = 0; i < TouchFrame::MaxContacts; ++i) {
      if ((active[i].used || (queuedUp & (1u << i))) &&
          OwnerType(active[i].actionKey >> 8) == OwnerType::Tap) return true;
    }
    return false;
  }
  void printStatus() {
    Serial.printf("PM2 TIMING tap_hold_ms=%u camera_gap_ms=%u trace=%u\n",
                  unsigned(TapHoldMs), unsigned(CameraGapMs), unsigned(trace.recording()));
    Serial.printf("PM2 REUSE delay_ms=%u action_gap_ms=%u wait_retries=%lu pending_up=%03X\n",
                  unsigned(ReuseMs), unsigned(ActionGapMs), (unsigned long)reuseWaits, unsigned(queuedUp));
    Serial.printf("PM2 TOUCH mounted=%u queued=%u sent=%lu full=%lu report_bytes=%u max_contacts=%u move_merge=%lu\n",
                  unsigned(tud_mounted()), unsigned(frames.size()), static_cast<unsigned long>(sent),
                  static_cast<unsigned long>(full), TouchFrame::ReportBytes, TouchFrame::MaxContacts,
                  static_cast<unsigned long>(merged));
  }
  explicit TouchHid(USBHID &h) : hid(h) { USBHID::addDevice(this, sizeof(descriptor)); }
  uint16_t _onGetDescriptor(uint8_t *out) override {
    memcpy(out, descriptor, sizeof(descriptor)); return sizeof(descriptor);
  }
  uint16_t _onGetFeature(uint8_t id, uint8_t *out, uint16_t n) override {
    if (id != Feature || !n) return 0;
    out[0] = TouchFrame::MaxContacts; return 1;
  }
  void setRotation(uint8_t value) { rotation = value; }
  void setMoveIntervalMs(uint16_t ms) { moveIntervalMs = ms ? ms : 1; }
private:
  bool recover(bool flushMoves = true) {
    if (!tud_mounted()) {
      trace.disconnected();
      frames.reset();
      queuedUp = inFlightUp = inFlightDown = cooling = recentDown = 0;
      nextId = 0;
      for (auto &p : active) p.used = false;
      needsClear = false;
      movePending = false;
      return false;
    }
    pump();
    if (flushMoves && !needsClear && movePending && frames.size() < 30) {
      const uint32_t now = millis();
      if (now - lastMoveAt >= moveIntervalMs && send(nullptr, false, true)) {
        lastMoveAt = now;
        movePending = false;
      }
    }
    if (needsClear && send(nullptr, true)) {
      for (auto &p : active) p.used = false;
      needsClear = false;
      movePending = false;
    }
    // A busy endpoint is normal. Keep held keys armed until actual disconnect.
    return !needsClear;
  }
  void release() {
    for (auto &p : active) if (p.used) { needsClear = true; break; }
    recover();
  }
  // Only TouchManager may change individual contacts. A busy endpoint is
  // backpressure, never a reason to clear other fingers.
  bool event(uint8_t action, uint8_t id, uint16_t x, uint16_t y, uint8_t orientation = 0xFF,
             uint8_t reserved = 0, uint16_t actionKey = 0) {
    if (needsClear || !tud_mounted()) return false;
    pump();
    Point *slot = nullptr;
    for (auto &p : active) {
      if (p.used && p.logicalId == id) slot = &p;
    }
    if (action == 1) {
      if (!slot) return true;
      if (send(slot)) {
        slot->used = false;
        movePending = false;
        return true;
      }
      return false;
    }
    // Reserve the final queue position for UP or an explicit reset.
    if (action == 0) {
      if (slot || frames.size() >= 30) return false;
      if (OwnerType(actionKey >> 8) == OwnerType::Camera && cameraMustWait(esp_timer_get_time())) return false;
      const int physical = freeId(reserved);
      if (physical < 0) return false;
      auto *empty = &active[physical];
      // queuedUp and cooling retain this action key even after used clears.
      *empty = {x, y, actionKey, id, orientation > 3 ? rotation : orientation, true};
      if (!send(nullptr, false, false, 1u << physical)) { empty->used = false; return false; }
      nextId = (physical + 1) % TouchFrame::MaxContacts;
      lastMoveAt = millis();
      movePending = false;
      return true;
    }
    if (action != 2 || !slot) return false;
    slot->x = x;
    slot->y = y;
    const uint32_t now = millis();
    if (movePending) ++merged;
    if (frames.size() < 30 && now - lastMoveAt >= moveIntervalMs && send(nullptr, false, true)) {
      lastMoveAt = now;
      movePending = false;
    } else movePending = true;
    return true;  // Latest coordinates are retained even while USB is busy.
  }
};
