#pragma once

namespace mapping {
struct Interval {
  uint16_t low, high;
  uint16_t sample() const { return low == high ? low : random(low, long(high) + 1); }
};

struct Motion {
  uint8_t joyStartPercent = 0, joyEndPercent = 0, joyAngle = 12, joyAmplitude = 5, toggle = 0x4D, cameraBounds = 1;
  Interval joyInterval{20, 50}, turnDuration{50, 90}, cameraIdle{80, 80};
  uint8_t joyHoldAngle = 0, joyHoldAmplitude = 0;
  Interval joyHoldInterval{20, 50};
};

constexpr uint8_t ShowCursor = 1, HideCursor = 2, Repeat = 4, Macro = 8, MouseDrag = 16, MaxSteps = 12;
struct Rule {
  uint8_t type = 0, count = 0;
  Interval gap{100, 100};
  uint8_t steps[MaxSteps] = {};
};

inline bool valid(Interval range, uint16_t minimum, uint16_t maximum) {
  return range.low >= minimum && range.high >= range.low && range.high <= maximum;
}
}
