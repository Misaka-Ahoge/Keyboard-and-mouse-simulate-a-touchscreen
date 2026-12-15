#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pm {
// Call under the adapter's critical section. On overload, retire the oldest
// event, never the newest state: a final key/button release must remain queued.
template<class T, size_t Capacity>
class InputQueue {
  static_assert(Capacity > 0, "Input queue must have room for a release");
  T events[Capacity] = {};
  size_t head = 0, count = 0;
public:
  bool push(const T &event) {
    const bool overflow = count == Capacity;
    if (overflow) { head = (head + 1) % Capacity; --count; }
    events[(head + count) % Capacity] = event;
    ++count;
    return !overflow;
  }
  bool pop(T &event) {
    if (!count) return false;
    event = events[head];
    head = (head + 1) % Capacity;
    --count;
    return true;
  }
  void clear() { head = count = 0; }
  size_t size() const { return count; }
};

struct InputStats {
  uint32_t received = 0, accepted = 0, rejected = 0, overflows = 0;
  uint32_t lastReceived = 0, lastAccepted = 0;
  size_t pending = 0;
};
}
