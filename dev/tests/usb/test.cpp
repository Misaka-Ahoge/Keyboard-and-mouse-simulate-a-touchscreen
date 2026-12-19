#include <cassert>
#include <cstdio>
#include <cstdint>
namespace pmusb { void captureFromHostTask(const uint8_t *) {} }
#include "HubHotplug.h"
bool connected = true, busy = true, controlBusy = false, submitOk = true;
uint32_t clockMs = 0;
uint32_t millis() { return clockMs; }
unsigned submissions = 0, deferrals = 0;
void (*queued)(void *) = nullptr;
bool tuh_mounted(uint8_t addr) { return connected && addr == 8; }
bool usbh_edpt_busy(uint8_t addr, uint8_t ep) { assert(addr == 8 && (ep == 0x81 || ep == 0)); return ep ? busy : controlBusy; }
bool hub_edpt_status_xfer(uint8_t addr) { assert(addr == 8); ++submissions; return submitOk; }
void usbh_defer_func(void (*cb)(void *), void *, bool isr) { assert(!isr && !queued); queued = cb; ++deferrals; }
void pump(uint32_t now) { clockMs = now; assert(queued); auto cb = queued; queued = nullptr; cb(nullptr); }
int main() {
  const uint8_t composite[] = {
    9,2,48,0,2,1,0,0x80,50,
    9,4,0,0,2,3,1,2,0, 7,5,1,3,64,0,1, 7,5,0x81,3,64,0,1,
    9,4,6,0,1,3,1,1,0, 7,5,0x83,3,64,0,1
  };
  pmhub::HidEndpoints endpoints;
  endpoints.parse(reinterpret_cast<const tusb_desc_configuration_t *>(composite));
  assert(endpoints.count == 2 && endpoints.input(0) == 0x81 && endpoints.input(6) == 0x83);
  assert(!endpoints.input(1));
  const uint8_t descriptor[] = {9,2,25,0,1,1,0,0x80,50, 9,4,0,0,1,9,0,0,0, 7,5,0x81,3,1,0,12};
  auto config = reinterpret_cast<const tusb_desc_configuration_t *>(descriptor);
  endpoints.parse(config);
  assert(!endpoints.count);
  pmhub::observeConfiguration(1, config);
  assert(pmhub::hubs[0].endpoint == 0);
  pmhub::observeConfiguration(8, config);
  assert(pmhub::hubs[0].endpoint == 0x81);
  pmhub::tick(0); pmhub::tick(1);
  assert(deferrals == 1 && submissions == 0);
  pump(0); assert(submissions == 0 && pmhub::hubs[0].checks == 1);
  pmhub::tick(24); assert(!queued);
  busy = false; pmhub::tick(250); pump(250); assert(submissions == 0);
  pmhub::tick(1000); pump(1000); assert(submissions == 0);
  pmhub::tick(1250); pump(1250);
  assert(submissions == 1 && pmhub::hubs[0].rearmed == 1);
  submitOk = false; pmhub::tick(2250); pump(2250);
  assert(submissions == 2 && pmhub::hubs[0].retries == 2 && pmhub::hubs[0].rearmed == 1);
  submitOk = true; pmhub::tick(3250); pump(3250); assert(submissions == 3);
  connected = false; pmhub::tick(3500); pump(3500); assert(submissions == 3);
  connected = true; busy = true; pmhub::tick(3750); pump(3750); assert(submissions == 3);
  busy = false; pmhub::tick(4000); pump(4000); assert(submissions == 3);
  controlBusy = true; pmhub::tick(5000); pump(5000); assert(submissions == 3);
  controlBusy = false; pmhub::tick(5250); pump(5250); assert(submissions == 4);
  busy = true; pmhub::tick(5500); pump(5500); assert(submissions == 4);
  uint8_t malformed[] = {9,2,11,0,1,1,0,0x80,50,0,4};
  pmhub::observeConfiguration(8, reinterpret_cast<const tusb_desc_configuration_t *>(malformed));
  assert(pmhub::hubs[0].endpoint == 0);
  puts("PASS: descriptor, defer, busy, retry, failure, disconnect, malformed descriptor");
}
