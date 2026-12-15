#include "../../firmware/input_board/UsbStall.h"
#include <cassert>

int main() {
  pmusb::StallDetector detector;
  pmusb::StallSample sample;
  sample.channelMask = 0x1f;
  sample.characteristics[0] = 0xc04ca040;
  sample.sizes[0] = 0x00080040;

  auto observe = [&](uint32_t time) {
    sample.at = time;
    sample.frame = time & 0xffff;
    return detector.observe(sample);
  };
  for (uint32_t time = 0; time < 600; time += 25) assert(observe(time) < pmusb::StallMs);
  assert(observe(599) == 599);
  assert(observe(600) == pmusb::StallMs);
  ++sample.transfers;
  assert(observe(625) == 0);
  assert(observe(650) == 25);
  ++sample.sizes[0];
  assert(observe(675) == 0);
  ++sample.topology;
  assert(observe(700) == 0);
  sample.at = 725;
  assert(detector.observe(sample) == 0); // USB frame counter did not advance.
  assert(observe(750) == 25);
  assert(observe(900) == 0); // No extrapolation across missing snapshots.
  sample.channelMask = 0;
  for (uint32_t time = 925; time <= 2000; time += 25) assert(observe(time) == 0);
  sample.channelMask = 0x1f;
  assert(observe(UINT32_MAX - 15) == 0);
  assert(observe(9) == 25);
}
