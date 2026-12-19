#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#ifdef _MSC_VER
#define __attribute__(attr)
#endif
using portMUX_TYPE = int;
constexpr int portMUX_INITIALIZER_UNLOCKED = 0, __ATOMIC_RELAXED = 0;
void portENTER_CRITICAL(int *lock) { assert(!(*lock)++); }
void portEXIT_CRITICAL(int *lock) { assert(!--(*lock)); }
unsigned uxTaskGetStackHighWaterMark(void *) { return 8192; }
uint32_t tick = 0;
uint32_t millis() { return tick; }
int core = 1;
int xPortGetCoreID() { return core; }
bool mounted = true;
bool tuh_mounted(uint8_t address) { return mounted && (address == 1 || address == 2 || address == 8); }
bool usbh_edpt_busy(uint8_t, uint8_t) { return false; }
template<class T> T __atomic_load_n(T *v, int) { return *v; }
template<class T> void __atomic_fetch_add(T *v, int delta, int) { *v += delta; }
#include "../../firmware/input_board/UsbDiagnostics.h"

// Register snapshots from 20:32:30, 20:35:15 and 20:36:19. Replay a
// stationary fault at the firmware's 25 ms cadence, not the logger's cadence.
void fault(unsigned shape) {
  USB_DWC = {};
  USB_DWC.gahbcfg_reg.val = 1;
  USB_DWC.gintsts_reg.val = 0x1420003b;
  USB_DWC.gintmsk_reg.val = 0x23000004;
  USB_DWC.hprt_reg.val = 0x21405;
  USB_DWC.haintmsk_reg.val = shape == 2 ? 1 : 15;
  auto &c = USB_DWC.host_chans;
  mounted = shape != 2;
  if (shape == 0) {
    c[0] = {0xc04c9840,0,0x7bb,0x80040};
    c[1] = {0xc08c8840,0,0x7bb,0x80040};
    c[2] = {0xc20c8801,0,0x7bb,0x80001};
    c[3] = {0xc08c9040,0,0x7bb,0x80040};
  } else if (shape == 1) {
    c[0] = {0xe04c9840,0,0x7bb,0x40080040};
    c[1] = {0x208c8840,0,0x7b9,0x80000040};
    c[2] = {0xe08c9040,0,0x7bb,0x00080040};
    c[3] = {0xc20c8801,0,0x7bb,0x00080001};
  } else {
    c[0] = {0xc0008008,0,0x5bb,0x40080008};
  }
  pmusb::event(HCD_EVENT_DEVICE_ATTACH);
}

uint32_t poll() {
  const uint8_t hubPolls[CFG_TUH_HUB] = {0x81};
  tick += 25;
  USB_DWC.hfnum_reg.frnum = tick & 0x3fff;
  pmusb::captureFromHostTask(hubPolls);
  uint32_t halt;
  bool rx;
  return pmusb::confirmedStall(halt, rx);
}

void hardwareTests() {
  pmusb::initCore = 1;
  for (unsigned i = 0; i < 3; ++i) {
    fault(i);
    auto retries = pmusb::snapshot().rxRetries;
    for (int ms=0; ms<100; ms+=25) assert(!poll() && USB_DWC.gintmsk_reg.val == 0x23000004);
    assert(!poll() && USB_DWC.gintmsk_reg.val == 0x23000014);
    assert(pmusb::snapshot().haltMask == (i == 0 ? 15 : i == 1 ? 13 : 1));
    if (i == 0) USB_DWC.gintmsk_reg.val &= ~pmusb::RxLevel;
    if (i == 1) USB_DWC.gintsts_reg.val &= ~pmusb::RxLevel;
    for (int ms=125; ms<600; ms+=25) assert(!poll());
    assert(poll() == 600 && pmusb::snapshot().rxFault);
    assert(pmusb::snapshot().rxRetries == retries + 1);
    uint32_t halt;
    bool rx;
    pmusb::event(HCD_EVENT_XFER_COMPLETE);
    assert(!pmusb::confirmedStall(halt, rx));
  }
  fault(1);
  for (int i=0;i<5;++i) assert(!poll());
  USB_DWC.gintsts_reg.val = 0x14200023;
  for (auto &c : USB_DWC.host_chans) c.hcchar_reg.val &= ~(1u<<30);
  pmusb::event(HCD_EVENT_XFER_COMPLETE);
  for (int i=0;i<6000;++i) assert(!poll()); // recovered, then idle 150 s
  assert(!pmusb::snapshot().rxFault);
  fault(0);
  USB_DWC.gintsts_reg.val = 0x14200023;
  USB_DWC.gintmsk_reg.val = 0x2300001c;
  for (int i=0;i<24;++i) assert(!poll());
  assert(poll()==600 && !pmusb::snapshot().rxFault); // legacy all-halted
  fault(1);
  core = 0;
  for (int i=0;i<8;++i) assert(!poll());
  assert(USB_DWC.gintmsk_reg.val == 0x23000004);
  core = 1;
  for (int i=0;i<50;++i) { pmusb::event(HCD_EVENT_XFER_COMPLETE); assert(!poll()); }
  assert(USB_DWC.gintmsk_reg.val == 0x23000004);
  for (unsigned port : {0x1000u,0x21000u,0x21505u,0x21407u}) {
    USB_DWC.hprt_reg.val = port;
    for (int i=0;i<35;++i) assert(!poll() && !pmusb::snapshot().rxFault);
    assert(USB_DWC.gintmsk_reg.val == 0x23000004);
  }
  puts("PASS board 1: full, partial and EP0 stalls, single RX retry, recovery, idle, hotplug and core guard");
}

int main() {
  hardwareTests();
  pmusb::StallDetector detector;
  pmusb::StallSample sample;
  sample.channelMask = 0x1f;
  sample.legacyStall = true;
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
