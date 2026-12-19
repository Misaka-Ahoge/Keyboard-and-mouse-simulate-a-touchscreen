#pragma once
#include "TouchHid.h"

struct TouchOwner {
  uint32_t generation = 0;
  OwnerType type = OwnerType::None;
  uint8_t index = 0;
  bool operator==(const TouchOwner &b) const {
    return generation == b.generation && type == b.type && index == b.index;
  }
  explicit operator bool() const { return generation != 0; }
};

// All operations run on the sketch loop. Callers retry DOWN only while their
// input is valid. Once finish() accepts an UP, the manager owns its retries.
class TouchManager {
  static constexpr uint8_t Capacity = TouchFrame::MaxContacts;
  static constexpr uint8_t MaxWaiting = 64;
  struct Slot { TouchOwner owner; uint8_t id; bool releasing; } slots[Capacity] = {};
  struct Request { TouchOwner owner; uint32_t since; uint8_t id; } queue[MaxWaiting] = {};
  TouchHid &output;
  uint8_t waiting = 0;
  uint32_t generation = 0, conflicts = 0, cancelled = 0, overflow = 0;
  uint32_t downRetries = 0, upRetries = 0, maxWait = 0;

  static bool shared(OwnerType type) {
    return type != OwnerType::Joystick && type != OwnerType::Camera && type != OwnerType::Remote;
  }
  Slot *byId(uint8_t id) {
    for (auto &s : slots) if (s.owner && s.id == id) return &s;
    return nullptr;
  }
  Slot *byOwner(const TouchOwner &o) {
    if (o) for (auto &s : slots) if (s.owner == o) return &s;
    return nullptr;
  }
  int queued(const TouchOwner &o) const {
    for (int i = 0; i < waiting; ++i) if (queue[i].owner == o) return i;
    return -1;
  }
  void removeAt(int i) {
    --waiting;
    for (; i < waiting; ++i) queue[i] = queue[i+1];
  }
  void releaseSlot(Slot &s) {
    if (output.event(1, s.id, 0, 0)) s = {};
    else { s.releasing = true; ++upRetries; }
  }
  void forget() {
    for (auto &s : slots) s = {};
    waiting = 0;  // Never rewind generation across mode/configuration changes.
  }
public:
  explicit TouchManager(TouchHid &device) : output(device) {}
  bool poll() {
    if (!output.recover(false)) { forget(); return false; }
    for (auto &s : slots) if (s.releasing) releaseSlot(s);
    if (!output.recover()) { forget(); return false; }
    return true;
  }
  void reset() {
    output.release();
    forget();  // output blocks new events until the clear frame is queued.
  }
  bool press(TouchOwner &o, OwnerType type, uint8_t index, uint8_t id,
             uint16_t x, uint16_t y, uint8_t rotation = 0xff) {
    if (type == OwnerType::None ||
        (type != OwnerType::Remote &&
         ((type == OwnerType::Joystick) != (id == 1) || (type == OwnerType::Camera) != (id == 2)))) {
      ++conflicts;
      return false;
    }
    int pos;
    if (!o) {
      if (waiting == MaxWaiting) { ++overflow; return false; }
      if (!++generation) ++generation;
      o = {generation, type, index};
      pos = waiting++;
      queue[pos] = {o, uint32_t(millis()), id};
    } else {
      if (o.type != type || o.index != index) { ++conflicts; return false; }
      if (auto *s = byOwner(o)) return s->id == id && !s->releasing;
      pos = queued(o);
      if (pos < 0 || queue[pos].id != id) { ++conflicts; return false; }
    }
    if (byId(id)) return false;
    Slot *empty = nullptr;
    uint8_t usedShared = 0;
    for (auto &s : slots) {
      if (s.releasing) return false;
      if (!s.owner) empty = &s;
      else if (shared(s.owner.type)) ++usedShared;
    }
    if (!empty || (shared(type) && usedShared >= Capacity - 2)) return false;
    // FIFO among eligible requests. An occupied macro ID must not block
    // unrelated keys, and shared requests never consume the two reservations.
    for (int i = 0; i < pos; ++i) {
      const auto &r = queue[i];
      if ((shared(type) || type == OwnerType::Remote) && !byId(r.id) &&
          (shared(r.owner.type) || type == OwnerType::Remote)) return false;
    }
    // Preserve room for joystick and camera even while shared IDs cool.
    const uint8_t reserved = shared(type) ? (!byId(1) + !byId(2)) : 0;
    // Macro/repeat and multi-placement taps share logical IDs. Distinguish
    // their actual bindings, but keep one identity across repeated presses.
    const uint16_t actionKey = (uint16_t(type) << 8) | index;
    if (!output.event(0, id, x, y, rotation, reserved, actionKey)) { ++downRetries; return false; }
    *empty = {o, id, false};
    const uint32_t elapsed = millis() - queue[pos].since;
    if (elapsed > maxWait) maxWait = elapsed;
    removeAt(pos);
    return true;
  }
  bool move(const TouchOwner &o, uint16_t x, uint16_t y) {
    auto *s = byOwner(o);
    if (!s || s->releasing) { ++conflicts; return false; }
    return output.event(2, s->id, x, y);
  }
  bool finish(TouchOwner &o) {
    if (!o) return true;
    if (auto *s = byOwner(o)) {
      if (s->releasing) { ++conflicts; return false; }
      releaseSlot(*s);
    } else {
      int i = queued(o);
      if (i < 0) { ++conflicts; return false; }
      removeAt(i);
      ++cancelled;
    }
    o = {};
    return true;
  }
  void printStatus() const {
    unsigned used = 0;
    for (const auto &s : slots) if (s.owner) ++used;
    Serial.printf("PM2 OWNER active=%u free=%u waiting=%u conflict=%lu cancelled=%lu overflow=%lu down_retry=%lu up_retry=%lu max_wait_ms=%lu\n",
                  used, Capacity-used, unsigned(waiting), (unsigned long)conflicts, (unsigned long)cancelled,
                  (unsigned long)overflow, (unsigned long)downRetries, (unsigned long)upRetries, (unsigned long)maxWait);
    static const char *names[] = {"None","Joystick","Camera","Cursor","Button","MouseDrag","Repeat","Macro","Tap","PC"};
    for (const auto &s : slots) if (s.owner)
      Serial.printf("PM2 SLOT id=%u owner=%s[%u] generation=%lu state=%s\n",
                    unsigned(s.id), names[uint8_t(s.owner.type)], unsigned(s.owner.index),
                    (unsigned long)s.owner.generation, s.releasing ? "RELEASING" : "HELD");
  }
};
