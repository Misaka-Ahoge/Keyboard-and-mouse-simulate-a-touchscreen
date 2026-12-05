#pragma once
#include <stdint.h>

// Each queued report is a full touchscreen snapshot. Only adjacent MOVE
// snapshots may be replaced, so short taps retain their down/up boundaries.
class TouchFrames {
  struct Frame { uint8_t data[61] = {}; bool move = false; } frames[32];
  uint8_t head = 0, tail = 0;
public:
  constexpr uint8_t size() const { return (head + 32 - tail) % 32; }
  constexpr const uint8_t *front() const { return frames[tail].data; }
  constexpr void pop() { tail = (tail + 1) % 32; }
  constexpr void reset() { head = tail = 0; }
  constexpr bool push(const uint8_t (&data)[61], bool move) {
    const uint8_t previous = (head + 31) % 32;
    const bool replace = move && size() && frames[previous].move;
    const uint8_t next = (head + 1) % 32;
    if (!replace && next == tail) return false;
    Frame &frame = frames[replace ? previous : head];
    for (uint8_t i = 0; i < 61; ++i) frame.data[i] = data[i];
    frame.move = move;
    if (!replace) head = next;
    return true;
  }
};
