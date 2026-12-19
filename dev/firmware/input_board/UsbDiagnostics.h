#pragma once
#include <Arduino.h>
#include <host/hcd.h>
#include <host/usbh_pvt.h>
#include <soc/usb_dwc_struct.h>
#include "UsbStall.h"

// ESP32-S3 only. Sample from the TinyUSB task, then print a copy from loop().
// Sampling never pops the FIFO or acknowledges interrupts. Only the separate
// retry path may restore the RX level interrupt after a confirmed fault.
namespace pmusb {
constexpr unsigned DeviceCount = CFG_TUH_DEVICE_MAX + CFG_TUH_HUB + 1;
struct Hid {
  uint8_t address = 0, index = 0, number = 0, protocol = 0;
  bool ready = false;
};
struct Device {
  bool mounted = false, controlBusy = false;
  uint8_t hidCount = 0, parent = 0;
};
struct Snapshot : HostRegisters {
  uint32_t at = 0, samples = 0, frame = 0, frameChangedAt = 0;
  uint32_t events = 0, transfers = 0, deferred = 0, other = 0, transferChangedAt = 0;
  uint32_t stackFreeBytes = 0, rxRetries = 0;
  int hostCore = -1;
  bool rxFault = false;
  uint32_t topology = 0, haltMask = 0, stallMs = 0;
  uint16_t hidUsed = 0;
  bool hidTruncated = false;
  Device devices[DeviceCount];
  Hid hid[CFG_TUH_HID];
};
static int initCore = -1;
static uint32_t eventCount = 0, transferCount = 0, deferredCount = 0, otherCount = 0, topologyCount = 0;
static Snapshot latest;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

// This hook also runs in interrupt context. Only lock-free counters belong here.
inline __attribute__((always_inline)) void event(uint32_t id) {
  __atomic_fetch_add(&eventCount, 1, __ATOMIC_RELAXED);
  if (id == HCD_EVENT_XFER_COMPLETE) __atomic_fetch_add(&transferCount, 1, __ATOMIC_RELAXED);
  else if (id == USBH_EVENT_FUNC_CALL) __atomic_fetch_add(&deferredCount, 1, __ATOMIC_RELAXED);
  else if (id == HCD_EVENT_DEVICE_ATTACH || id == HCD_EVENT_DEVICE_REMOVE)
    __atomic_fetch_add(&topologyCount, 1, __ATOMIC_RELAXED);
  else __atomic_fetch_add(&otherCount, 1, __ATOMIC_RELAXED);
}

inline StallSample stalledChannels(const Snapshot &sample, const uint8_t (&busyHubEndpoints)[CFG_TUH_HUB]) {
  StallSample result;
  result.at = sample.at;
  result.frame = sample.frame;
  result.transfers = sample.transfers;
  result.topology = sample.topology;

  result.capture(sample);
  // The original all-halted check still requires a hub, keyboard and mouse.
  // A masked RX FIFO can also strand a partial set of channels or address 0.
  if (!result.channelMask || result.haltMask != result.channelMask || sample.hidTruncated) return result;
  bool devicesWithHaltedIn[DeviceCount] = {};
  bool hubWithHaltedPoll[CFG_TUH_HUB] = {};
  for (unsigned i = 0; i < ChannelCount; ++i) {
    if (!(sample.channelMask & (1u << i))) continue;
    const uint32_t c = sample.channels[i].characteristics;
    const unsigned address = (c >> 22) & 0x7f;
    if (((c >> 18) & 3) != 3 || !(c & (1u << 15)) || !address || address >= DeviceCount) continue;
    devicesWithHaltedIn[address] = true;
    if (address > CFG_TUH_DEVICE_MAX) {
      const unsigned hub = address - CFG_TUH_DEVICE_MAX - 1;
      hubWithHaltedPoll[hub] = busyHubEndpoints[hub] == (0x80u | ((c >> 11) & 0xf));
    }
  }

  uint8_t protocols[CFG_TUH_HUB] = {};
  for (unsigned i = 0; i < sample.hidUsed; ++i) {
    const Hid &hid = sample.hid[i];
    const unsigned parent = sample.devices[hid.address].parent;
    if (hid.ready || !devicesWithHaltedIn[hid.address] || parent <= CFG_TUH_DEVICE_MAX || parent >= DeviceCount)
      continue;
    const unsigned hub = parent - CFG_TUH_DEVICE_MAX - 1;
    if (hid.protocol == HID_ITF_PROTOCOL_KEYBOARD) protocols[hub] |= 1;
    if (hid.protocol == HID_ITF_PROTOCOL_MOUSE) protocols[hub] |= 2;
    if (hubWithHaltedPoll[hub] && protocols[hub] == 3) result.legacyStall = true;
  }
  return result;
}

inline void readRegisters(HostRegisters &regs) {
  regs.ahb = USB_DWC.gahbcfg_reg.val;
  regs.status = USB_DWC.gintsts_reg.val;
  regs.mask = USB_DWC.gintmsk_reg.val;
  regs.port = USB_DWC.hprt_reg.val;
  regs.clock = USB_DWC.pcgcctl_reg.val;
  regs.channelStatus = USB_DWC.haint_reg.val;
  regs.channelMask = USB_DWC.haintmsk_reg.val;
  for (unsigned i = 0; i < ChannelCount; ++i) {
    const auto &channel = USB_DWC.host_chans[i];
    regs.channels[i] = {channel.hcchar_reg.val, channel.hcint_reg.val,
                        channel.hcintmsk_reg.val, channel.hctsiz_reg.val};
  }
}

inline bool unchanged(uint32_t transfers, uint32_t topology) {
  return transfers == __atomic_load_n(&transferCount, __ATOMIC_RELAXED) &&
         topology == __atomic_load_n(&topologyCount, __ATOMIC_RELAXED);
}

inline bool restoreRxInterrupt(const StallSample &stall) {
  if (xPortGetCoreID() != initCore) return false;
  // The IRQ and worker share one core. Exclude the IRQ across the final
  // snapshot and single-bit update. The ISR itself drains all queued data.
  HostRegisters live;
  StallSample current;
  portENTER_CRITICAL(&mux);
  readRegisters(live);
  current.capture(live);
  current.transfers = __atomic_load_n(&transferCount, __ATOMIC_RELAXED);
  current.topology = __atomic_load_n(&topologyCount, __ATOMIC_RELAXED);
  const bool retry = current.maskedRx && current.sameTransfers(stall);
  if (retry) USB_DWC.gintmsk_reg.val = live.mask | RxLevel;
  portEXIT_CRITICAL(&mux);
  return retry;
}

inline void captureFromHostTask(const uint8_t (&busyHubEndpoints)[CFG_TUH_HUB]) {
  // The host task is the sole writer. Keep sampling outside the publication lock.
  static uint32_t samples = 0, lastFrame = 0, frameChangedAt = 0;
  static uint32_t lastTransfers = 0, transferChangedAt = 0;
  static StallDetector detector;
  static uint32_t rxRetries = 0;
  Snapshot sample;
  sample.hostCore = xPortGetCoreID();
  sample.at = millis();
  sample.samples = ++samples;
  sample.events = __atomic_load_n(&eventCount, __ATOMIC_RELAXED);
  sample.transfers = __atomic_load_n(&transferCount, __ATOMIC_RELAXED);
  sample.deferred = __atomic_load_n(&deferredCount, __ATOMIC_RELAXED);
  sample.other = __atomic_load_n(&otherCount, __ATOMIC_RELAXED);
  sample.topology = __atomic_load_n(&topologyCount, __ATOMIC_RELAXED);
  sample.frame = USB_DWC.hfnum_reg.frnum;
  if (samples == 1 || sample.frame != lastFrame) frameChangedAt = sample.at;
  if (samples == 1 || sample.transfers != lastTransfers) transferChangedAt = sample.at;
  lastFrame = sample.frame;
  lastTransfers = sample.transfers;
  sample.frameChangedAt = frameChangedAt;
  sample.transferChangedAt = transferChangedAt;
  readRegisters(sample);
  sample.stackFreeBytes = uxTaskGetStackHighWaterMark(nullptr);
  for (unsigned address = 1; address < DeviceCount; ++address) {
    auto &device = sample.devices[address];
    device.mounted = tuh_mounted(address);
    if (!device.mounted) continue;
    device.controlBusy = usbh_edpt_busy(address, 0);
    if (address > CFG_TUH_DEVICE_MAX) continue;
    tuh_bus_info_t bus = {};
    if (tuh_bus_info_get(address, &bus)) device.parent = bus.hub_addr;
    device.hidCount = tuh_hid_itf_get_count(address);
    // HID indices can have gaps and are not necessarily 0..device.hidCount-1.
    // Query every allocated slot so composite devices are not omitted/mislabelled.
    for (unsigned index = 0; index < CFG_TUH_HID; ++index) {
      tuh_itf_info_t info = {};
      if (!tuh_hid_mounted(address, index) || !tuh_hid_itf_get_info(address, index, &info)) continue;
      if (sample.hidUsed == CFG_TUH_HID) {
        sample.hidTruncated = true;
        continue;
      }
      sample.hid[sample.hidUsed++] = {uint8_t(address), uint8_t(index), info.desc.bInterfaceNumber,
                                     tuh_hid_interface_protocol(address, index),
                                     tuh_hid_receive_ready(address, index)};
    }
  }
  const StallSample stall = stalledChannels(sample, busyHubEndpoints);
  sample.stallMs = detector.observe(stall);
  sample.rxFault = detector.isRxFault();
  sample.haltMask = sample.rxFault || stall.legacyStall ? stall.haltMask : 0;
  if (detector.shouldRetry() && restoreRxInterrupt(stall)) {
    detector.markRetried();
    ++rxRetries;
    sample.stallMs = 0; // Never restart on the same sample as a retry.
  }
  sample.rxRetries = rxRetries;
  portENTER_CRITICAL(&mux);
  latest = sample;
  portEXIT_CRITICAL(&mux);
}

inline Snapshot snapshot() {
  portENTER_CRITICAL(&mux);
  Snapshot copy = latest;
  portEXIT_CRITICAL(&mux);
  return copy;
}

inline uint32_t confirmedStall(uint32_t &haltMask, bool &rxFault) {
  portENTER_CRITICAL(&mux);
  const uint32_t duration = latest.stallMs, at = latest.at;
  const uint32_t transfers = latest.transfers, topology = latest.topology;
  haltMask = latest.haltMask;
  rxFault = latest.rxFault;
  portEXIT_CRITICAL(&mux);
  return restartDue(duration, millis() - at, unchanged(transfers, topology)) ? duration : 0;
}

inline void printStatus(const Snapshot &sample) {
  const uint32_t now = millis();
  if (!sample.samples) {
    Serial.println("PM1 USB_DIAG samples=0 waiting_for_host=1");
    return;
  }
  Serial.printf("PM1 USB_DIAG samples=%lu sample_age_ms=%lu frame=%lu frame_age_ms=%lu events=%lu xfer=%lu xfer_age_ms=%lu deferred=%lu other=%lu host_stack_free_bytes=%lu hid_truncated=%u\n",
                static_cast<unsigned long>(sample.samples), static_cast<unsigned long>(now - sample.at),
                static_cast<unsigned long>(sample.frame), static_cast<unsigned long>(now - sample.frameChangedAt),
                static_cast<unsigned long>(sample.events), static_cast<unsigned long>(sample.transfers),
                static_cast<unsigned long>(now - sample.transferChangedAt),
                static_cast<unsigned long>(sample.deferred), static_cast<unsigned long>(sample.other),
                static_cast<unsigned long>(sample.stackFreeBytes), unsigned(sample.hidTruncated));
  Serial.printf("PM1 DWC ahb=%08lx gint=%08lx mask=%08lx port=%08lx clock=%08lx haint=%08lx hmask=%08lx\n",
                static_cast<unsigned long>(sample.ahb), static_cast<unsigned long>(sample.status),
                static_cast<unsigned long>(sample.mask), static_cast<unsigned long>(sample.port),
                static_cast<unsigned long>(sample.clock), static_cast<unsigned long>(sample.channelStatus),
                static_cast<unsigned long>(sample.channelMask));
  Serial.printf("PM1 USB_STALL halt_mask=%02lx stable_ms=%lu\n",
                static_cast<unsigned long>(sample.haltMask), static_cast<unsigned long>(sample.stallMs));
  Serial.printf("PM1 USB_RX init_core=%d host_core=%d blocked=%u unmask_attempts=%lu\n",
                initCore, sample.hostCore, unsigned(sample.rxFault), static_cast<unsigned long>(sample.rxRetries));
  for (unsigned i = 0; i < ChannelCount; ++i) {
    const auto &channel = sample.channels[i];
    const uint32_t c = channel.characteristics;
    Serial.printf("PM1 CH slot=%u addr=%u ep=%u in=%u type=%u enabled=%u disabling=%u char=%08lx irq=%08lx mask=%08lx size=%08lx\n",
                  i, unsigned((c >> 22) & 0x7f), unsigned((c >> 11) & 0xf), unsigned((c >> 15) & 1),
                  unsigned((c >> 18) & 3), unsigned(c >> 31), unsigned((c >> 30) & 1),
                  static_cast<unsigned long>(c), static_cast<unsigned long>(channel.interrupts),
                  static_cast<unsigned long>(channel.mask), static_cast<unsigned long>(channel.size));
  }
}
}
