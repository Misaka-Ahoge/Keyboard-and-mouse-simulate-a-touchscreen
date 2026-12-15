#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <thread>
#include <atomic>
#include "../../firmware/input_board/KeyboardReport.h"
#include "../../firmware/input_board/KeyboardInput.h"
using pm::KeyboardDecode;
const uint8_t descriptor[] = {
  0x05,1, 0x09,6, 0xa1,1,
  0x05,7, 0x19,0xe0, 0x29,0xe7, 0x15,0, 0x25,1, 0x75,1, 0x95,8, 0x81,2,
  0x95,1, 0x75,8, 0x81,1,
  0x95,5, 0x75,1, 0x05,8, 0x19,1, 0x29,5, 0x91,2,
  0x95,1, 0x75,3, 0x91,1,
  0x95,6, 0x75,8, 0x15,0, 0x25,0x65, 0x05,7, 0x19,0, 0x29,0x65, 0x81,0, 0xc0
};
std::vector<pm::KeyboardReport> delivered;
void onKeys(uint8_t modifiers, const uint8_t codes[6], void *) {
  pm::KeyboardReport event{modifiers};
  memcpy(event.codes,codes,6);
  delivered.push_back(event);
}
int main() {
  pm::KeyboardReportMap map;
  assert(map.parse(descriptor, sizeof(descriptor)));
  uint8_t raw[8] = {2,0,0x1a,0x04,0x1a,0,0,0};
  pm::KeyboardReport state;
  assert(map.decode(raw, 8, state) == KeyboardDecode::Accepted);
  assert(state.modifiers == 2 && state.codes[0] == 4 && state.codes[1] == 0x1a && !state.codes[2]);
  const auto saved = state;
  auto unchanged = [&] { assert(state.modifiers == saved.modifiers && !memcmp(state.codes, saved.codes, 6)); };
  assert(map.decode(nullptr, 8, state) == KeyboardDecode::Rejected); unchanged();
  for (size_t n = 0; n < 8; ++n) { assert(map.decode(raw,n,state) == KeyboardDecode::Rejected); unchanged(); }
  uint8_t longFrame[9] = {}; assert(map.decode(longFrame,9,state) == KeyboardDecode::Rejected); unchanged();
  raw[1] = 2; assert(map.decode(raw,8,state) == KeyboardDecode::Rejected); unchanged(); raw[1] = 0;
  for (const auto code : {1,2,3,0xa5,0xaf,0xde,0xdf,0xe8,0xff}) {
    raw[2] = uint8_t(code); assert(map.decode(raw,8,state) == KeyboardDecode::Rejected); unchanged();
  }
  for (const auto code : {4,0xa4,0xb0,0xdd}) {
    raw[2] = uint8_t(code); assert(map.decode(raw,8,state) == KeyboardDecode::Accepted);
  }
  memset(raw,0,8); raw[2] = 0xe7;
  assert(map.decode(raw,8,state) == KeyboardDecode::Accepted && state.modifiers == 0x80 && !state.codes[0]);
  memset(raw,0,8); assert(map.decode(raw,8,state) == KeyboardDecode::Accepted && !state.modifiers && !state.codes[0]);
  std::vector<uint8_t> numbered = {0x85,7};
  numbered.insert(numbered.end(), descriptor, descriptor + sizeof(descriptor));
  // A consumer report in the same interface must never become keyboard input.
  const uint8_t consumer[] = {0x85,9,0x05,0x0c,0x09,1,0xa1,1,0x75,8,0x95,8,0x81,2,0xc0};
  numbered.insert(numbered.end(), consumer, consumer + sizeof(consumer));
  KeyboardInput input;
  input.setNotifyOnChangeOnly(true);
  input.setReportCallback(onKeys);
  assert(!input.claim(1,0,2,descriptor,sizeof(descriptor)));
  assert(input.claim(1,0,1,numbered.data(),uint16_t(numbered.size())));
  input.dispatchReportCallback(); delivered.clear();
  uint8_t valid[9] = {7,2,0,0x1a,0x1a};
  input.onReport(2,0,valid,9); input.onReport(1,1,valid,9); assert(!input.updates);
  input.onReport(1,0,valid,9);
  input.dispatchReportCallback();
  assert(!input.updates && delivered.size() == 1 && delivered.back().modifiers == 2 && delivered.back().codes[0] == 0x1a && !delivered.back().codes[1]);
  valid[2] = 2; input.onReport(1,0,valid,9);
  input.dispatchReportCallback();
  assert(delivered.size() == 1 && input.stats().rejected == 1);
  valid[0] = 9; input.onReport(1,0,valid,9);
  input.dispatchReportCallback();
  assert(delivered.size() == 1 && input.stats().rejected == 1);
  testProtocol = HID_PROTOCOL_BOOT;
  KeyboardInput bootInput;
  bootInput.setNotifyOnChangeOnly(true); bootInput.setReportCallback(onKeys);
  assert(bootInput.claim(2,0,1,numbered.data(),uint16_t(numbered.size())));
  bootInput.dispatchReportCallback(); delivered.clear();
  uint8_t bootRaw[8] = {0,0,0x1a};
  bootInput.onReport(2,0,bootRaw,8);
  bootInput.dispatchReportCallback();
  assert(delivered.size() == 1 && delivered.back().codes[0] == 0x1a);
  bootInput.onReport(2,0,valid,9);
  assert(!bootInput.updates && bootInput.stats().rejected == 1);
  // Fill beyond capacity, ending in release; duplicate filtering must not lose it.
  for (unsigned i = 0; i < 100; ++i) {
    bootRaw[2] = i % 2 ? 0x04 : 0x1a;
    bootInput.onReport(2,0,bootRaw,8);
  }
  memset(bootRaw,0,8); bootInput.onReport(2,0,bootRaw,8);
  bootInput.onReport(2,0,bootRaw,8);
  assert(bootInput.stats().pending == 32 && bootInput.stats().overflows > 0);
  const auto before = delivered.size();
  bootInput.dispatchReportCallback();
  assert(delivered.size() == before + 8 && bootInput.stats().pending == 24);
  for (unsigned i = 0; i < 3; ++i) bootInput.dispatchReportCallback();
  assert(!delivered.back().modifiers && !delivered.back().codes[0] && !bootInput.stats().pending);
  assert(bootInput.stats().accepted == 103 && bootInput.stats().received == 104);
  assert(bootInput.stats().lastReceived == testNow);
  // Unrelated unmount does not clear this keyboard. A real replug does.
  bootRaw[2] = 0x1a; bootInput.onReport(2,0,bootRaw,8);
  bootInput.onUnmount(3,0); assert(bootInput.stats().pending == 1);
  bootInput.onUnmount(2,0);
  assert(bootInput.claim(2,0,1,numbered.data(),uint16_t(numbered.size())));
  bootInput.dispatchReportCallback(); assert(!delivered.back().codes[0]);
  bootInput.onReport(2,0,bootRaw,8); bootInput.dispatchReportCallback(); assert(delivered.back().codes[0] == 0x1a);
  bootInput.onUnmount(2,0); bootInput.dispatchReportCallback(); assert(!delivered.back().codes[0]);
  // USB producer and loop consumer use the same adapter concurrently.
  assert(bootInput.claim(2,0,1,numbered.data(),uint16_t(numbered.size())));
  std::atomic<bool> done{false};
  std::thread producer([&] {
    uint8_t report[8] = {};
    for (unsigned i=0; i<50000; ++i) {
      report[2] = i % 2 ? 0 : 0x1a;
      bootInput.onReport(2,0,report,8);
    }
    done.store(true);
  });
  while (!done.load()) bootInput.dispatchReportCallback();
  producer.join();
  while (bootInput.stats().pending) bootInput.dispatchReportCallback();
  assert(!delivered.back().modifiers && !delivered.back().codes[0]);
  assert(bootInput.stats().accepted == 50000);
  testProtocol = 1;
  assert(map.parse(numbered.data(), numbered.size()));
  uint8_t frame[9] = {7,0,0,0x1a};
  assert(map.decode(frame,9,state) == KeyboardDecode::Accepted && state.codes[0] == 0x1a);
  frame[0] = 9; assert(map.decode(frame,9,state) == KeyboardDecode::Ignored && state.codes[0] == 0x1a);
  frame[0] = 8; assert(map.decode(frame,9,state) == KeyboardDecode::Rejected && state.codes[0] == 0x1a);
  frame[0] = 7; assert(map.decode(frame,8,state) == KeyboardDecode::Rejected);
  assert(map.decode(frame + 1,8,state) == KeyboardDecode::Rejected);
  for (size_t n = 0; n < sizeof(descriptor); ++n) assert(!map.parse(descriptor,n));
  auto malformed = std::vector<uint8_t>(descriptor,descriptor + sizeof(descriptor));
  malformed[5] = 2; assert(!map.parse(malformed.data(),malformed.size()));
  malformed.assign(descriptor,descriptor + sizeof(descriptor));
  malformed[17] = 7; assert(!map.parse(malformed.data(),malformed.size()));
  pm::KeyboardReport reports[2] = {{2,{4,4,0x1a}}, {1,{0x1a,5}}};
  auto merged = pm::mergeKeyboardReports(reports);
  assert(merged.modifiers == 3 && merged.codes[0] == 4 && merged.codes[1] == 5 && merged.codes[2] == 0x1a && !merged.codes[3]);
  puts("PASS: boot and numbered reports, foreign report ID, length, reserved byte, usages, rollover preservation, release, modifiers, dedup, malformed descriptors, merge");
  puts("PASS: project keyboard queue preserves final release on overload, bounds dispatch, clears replug state, validates before delivery");
  puts("PASS: 50000 keyboard reports with concurrent producer/consumer finish released");
}
