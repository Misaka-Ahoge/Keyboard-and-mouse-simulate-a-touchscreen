#pragma once
#include <Arduino.h>
#include <USB.h>
#include <USBHID.h>
#include <tusb.h>
#include <esp_timer.h>
#include "TouchFrames.h"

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
  struct Point { uint16_t x, y; uint8_t id, rotation; bool used; } active[TouchFrame::MaxContacts] = {};
  bool needsClear = false;
  TouchFrames frames;
  uint32_t sent = 0, full = 0, merged = 0;
  uint8_t rotation = 0;
  uint16_t moveIntervalMs = 1;
  uint32_t lastMoveAt = 0;
  bool movePending = false;
  void pump() {
    if (frames.size() && hid.ready() && tud_hid_n_report(0, Report, frames.front(), TouchFrame::ReportBytes)) {
      frames.advance();
      ++sent;
    }
  }
  void point(uint8_t *out, const Point &p, bool down) {
    uint16_t x = p.x, y = p.y;
    // Inverse of Android's natural-to-display rotation; calibrate with --rotation.
    switch (p.rotation) {
      case 1: x = Limit - p.y; y = p.x; break;
      case 2: x = Limit - p.x; y = Limit - p.y; break;
      case 3: x = p.y; y = Limit - p.x; break;
    }
    out[0] = down; out[1] = p.id;
    pm::put16(out + 2, x); pm::put16(out + 4, y);
    out[6] = down ? VirtualPressure : 0;
    out[7] = out[8] = down ? VirtualContactSize : 0;
  }
  bool send(const Point *up = nullptr, bool clear = false, bool move = false) {
    pump();
    TouchFrame frame;
    for (auto &p : active) {
      if (p.used) point(frame.addContact(), p, !clear);
    }
    if (up) point(frame.addContact(), *up, false);
    frame.finish(uint16_t(esp_timer_get_time() / 100));
    // Preserve down/up boundaries. Consecutive movement snapshots can share
    // the newest queued frame while the USB endpoint is occupied.
    if (!frames.push(frame, move)) { ++full; return false; }
    pump();
    return true;
  }
public:
  void printStatus() {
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
      frames.reset();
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
  bool event(uint8_t action, uint8_t id, uint16_t x, uint16_t y, uint8_t orientation = 0xFF) {
    if (needsClear || !tud_mounted()) return false;
    pump();
    Point *slot = nullptr, *empty = nullptr;
    for (auto &p : active) {
      if (p.used && p.id == id) slot = &p;
      if (!p.used && !empty) empty = &p;
    }
    if (action == 1) {
      if (!slot) return true;
      Point up = *slot;
      slot->used = false;
      if (send(&up)) {
        movePending = false;
        return true;
      }
      *slot = up;
      return false;
    }
    // Reserve the final queue position for UP or an explicit reset.
    if (action == 0) {
      if (slot || !empty || frames.size() >= 30) return false;
      *empty = {x, y, id, orientation > 3 ? rotation : orientation, true};
      if (!send()) { empty->used = false; return false; }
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
