#include <cassert>
#include <cstdio>
#include <vector>
#include "../../firmware/input_board/MouseInput.h"
const uint8_t descriptor[] = {
  0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,
  0x05,9,0x19,1,0x29,3,0x15,0,0x25,1,0x95,3,0x75,1,0x81,2,
  0x95,1,0x75,5,0x81,1,0x05,1,0x09,0x30,0x09,0x31,0x09,0x38,
  0x15,0x81,0x25,0x7f,0x75,8,0x95,3,0x81,6,0xc0,0xc0
};
std::vector<pm::MouseReport> delivered;
MouseInput *refill = nullptr;
void onMouse(int16_t x, int16_t y, uint8_t buttons, int8_t wheel, void *) {
  delivered.push_back({x,y,buttons,wheel});
  if (refill) { const uint8_t report[] = {0,1,2,0}; refill->onReport(1,0,report,4); }
}
int main() {
  MouseInput input;
  input.setReportCallback(onMouse);
  assert(input.claim(1,0,2,descriptor,sizeof(descriptor)));
  input.dispatchReportCallback(); delivered.clear();
  const uint8_t press[] = {1,5,0xfb,1};
  const uint8_t release[] = {0,0,0,0};
  input.onReport(2,0,press,4); assert(!input.stats().received);
  input.onReport(1,0,press,4); input.onReport(1,0,release,4);
  input.dispatchReportCallback();
  assert(delivered.size() == 2 && delivered[0].buttons == 1 && delivered[0].x == 5 && delivered[0].y == -5 && delivered[0].wheel == 1);
  assert(!delivered.back().buttons);
  for (unsigned i=0; i<100; ++i) input.onReport(1,0,press,4);
  input.onReport(1,0,release,4);
  assert(input.stats().pending == 32 && input.stats().overflows == 69);
  for (unsigned i=0; i<4; ++i) input.dispatchReportCallback();
  assert(!input.stats().pending && !delivered.back().buttons);
  input.onReport(1,0,press,1); assert(input.stats().rejected == 1 && !input.stats().pending);
  // A producer refilling during every callback cannot trap USBHost.task().
  refill = &input; input.onReport(1,0,press,4);
  const auto before = delivered.size(); input.dispatchReportCallback();
  assert(delivered.size() == before+8 && input.stats().pending == 1);
  refill = nullptr;
  input.onUnmount(2,0); input.dispatchReportCallback(); assert(delivered.back().x == 1);
  input.onReport(1,0,press,4); input.onUnmount(1,0);
  assert(input.claim(1,0,2,descriptor,sizeof(descriptor)));
  input.dispatchReportCallback(); assert(!delivered.back().buttons && !delivered.back().x);
  puts("PASS: mouse order, signed motion, release on overload, bounded dispatch with live producer, invalid report, replug clearing");
}
