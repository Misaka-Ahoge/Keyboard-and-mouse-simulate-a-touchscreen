#pragma once
#include <Arduino.h>
#include <new>
#include "TouchFrames.h"

// The sketch loop is the only producer and consumer. Allocate once when armed.
// During capture there is no formatting, flash access or serial output.
class TouchTrace {
  struct Entry {
    uint32_t us;
    uint16_t key, x, y;
    uint8_t id;
    char event;
  };
  static_assert(sizeof(Entry) == 12);
  static constexpr unsigned Capacity = 4096;
  Entry *entries = nullptr;
  unsigned head = 0, count = 0, remaining = 0;
  bool exporting = false;
  uint16_t held = 0;
  uint16_t lastX[TouchFrame::MaxContacts] = {}, lastY[TouchFrame::MaxContacts] = {};

  void add(Entry e) {
    entries[head] = e;
    head = (head + 1) % Capacity;
    if (count < Capacity) ++count;
  }
public:
  bool recording() const { return entries && !exporting; }

  void command(uint8_t type, HardwareSerial &port) {
    if (type == 'A') {
      if (!entries) entries = new (std::nothrow) Entry[Capacity];
      head = count = remaining = held = 0;
      exporting = false;
      port.printf("PM2 TRACE %s\n", entries ? "ARMED" : "NO_MEMORY");
    } else if (type == 'T' && entries && !exporting) {
      exporting = true;
      remaining = count;
      port.printf("PM2 TRACE BEGIN %u\n", count);
    } else if (type == 'E') {
      delete[] entries;
      entries = nullptr;
      exporting = false;
      held = 0;
      port.printf("PM2 TRACE OFF\n");
    }
  }
  void exportNext(HardwareSerial &port) {
    if (!exporting || port.availableForWrite() < 64) return;
    if (remaining) {
      const Entry &e = entries[(head + Capacity - remaining) % Capacity];
      port.printf("%lu,%c,%u,%u,%u,%d,%d\n", (unsigned long)e.us, e.event,
                  unsigned(e.id), unsigned(e.key >> 8), unsigned(e.key & 255),
                  e.event == 'M' ? int(int16_t(e.x)) : int(e.x),
                  e.event == 'M' ? int(int16_t(e.y)) : int(e.y));
      --remaining;
      return;
    }
    port.printf("PM2 TRACE END\n");
    head = count = held = 0;
    exporting = false;
  }
  void mouse(uint32_t us, int16_t dx, int16_t dy, uint8_t buttons) {
    add({us, 0, uint16_t(dx), uint16_t(dy), buttons, 'M'});
  }
  void disconnected() {
    if (recording() && held) add({uint32_t(esp_timer_get_time()), 0, 0, 0, 0, 'X'});
    held = 0;
  }
  // Read the submitted snapshot, not the current (possibly newer) coordinates.
  // A queued release protects the physical ID and its owner until completion.
  template<class Points>
  void frame(uint32_t us, const TouchFrame &f, const Points &points) {
    for (unsigned i = 0; i < f.contacts; ++i) {
      const auto *p = f.reports[i / TouchFrame::ContactsPerReport] +
                      (i % TouchFrame::ContactsPerReport) * TouchFrame::ContactBytes;
      const uint8_t id = p[1];
      const uint16_t bit = 1u << id;
      const uint16_t x = pm::u16(p + 2), y = pm::u16(p + 4);
      const char event = !p[0] ? 'U' : (f.pressed & bit) ? 'D' : (held & bit) ? 'V' : 'S';
      if (event == 'V' && lastX[id] == x && lastY[id] == y) continue;
      add({us, points[id].actionKey, x, y, id, event});
      if (p[0]) held |= bit;
      else held &= ~bit;
      lastX[id] = x;
      lastY[id] = y;
    }
  }
};
