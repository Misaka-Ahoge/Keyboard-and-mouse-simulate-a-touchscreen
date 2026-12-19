#pragma once
#include <Arduino.h>
#include <host/hub.h>
#include <host/usbh_pvt.h>
#include "UsbDiagnostics.h"

namespace pmhub {
// Diagnostic mapping only. Interface numbers can be sparse and are independent
// of TinyUSB's global HID slot indices.
struct HidEndpoints {
  struct Entry { uint8_t number, ep; } entries[CFG_TUH_HID] = {};
  unsigned count = 0;
  void parse(const tusb_desc_configuration_t *config) {
    count = 0;
    const auto *bytes = reinterpret_cast<const uint8_t *>(config);
    const uint16_t length = tu_le16toh(config->wTotalLength);
    const tusb_desc_interface_t *itf = nullptr;
    for (unsigned offset = config->bLength; offset + 2 <= length && count < CFG_TUH_HID;) {
      const uint8_t size = bytes[offset], type = bytes[offset + 1];
      if (size < 2 || offset + size > length) break;
      if (type == TUSB_DESC_INTERFACE) {
        itf = size >= sizeof(tusb_desc_interface_t) ?
              reinterpret_cast<const tusb_desc_interface_t *>(bytes + offset) : nullptr;
      } else if (itf && itf->bInterfaceClass == TUSB_CLASS_HID && !itf->bAlternateSetting &&
                 type == TUSB_DESC_ENDPOINT && size >= sizeof(tusb_desc_endpoint_t)) {
        const auto *ep = reinterpret_cast<const tusb_desc_endpoint_t *>(bytes + offset);
        if ((ep->bEndpointAddress & 0x80) && ep->bmAttributes.xfer == TUSB_XFER_INTERRUPT) {
          entries[count++] = {itf->bInterfaceNumber, ep->bEndpointAddress};
          itf = nullptr;
        }
      }
      offset += size;
    }
  }
  uint8_t input(uint8_t number) const {
    for (unsigned i = 0; i < count; ++i) if (entries[i].number == number) return entries[i].ep;
    return 0;
  }
};

// Hub interrupt polling can be left idle when a submission loses a host channel
// during child enumeration. Retry idle endpoints on the TinyUSB task, keeping
// an ordinary pending/NAKing transfer intact.
struct State {
  uint8_t endpoint = 0;
  bool busy = false;
  uint32_t idleSince = 0;
  uint32_t checks = 0, retries = 0, rearmed = 0;
};
static State hubs[CFG_TUH_HUB];
static bool pending = false;
static uint32_t nextCheck = 0;

inline void observeConfiguration(uint8_t address, const tusb_desc_configuration_t *config) {
  if (address <= CFG_TUH_DEVICE_MAX || address > CFG_TUH_DEVICE_MAX + CFG_TUH_HUB) return;
  auto &hub = hubs[address - CFG_TUH_DEVICE_MAX - 1];
  hub = {};
  const auto *bytes = reinterpret_cast<const uint8_t *>(config);
  const uint16_t length = tu_le16toh(config->wTotalLength);
  bool hubInterface = false;
  for (uint16_t offset = config->bLength; offset + 2 <= length;) {
    const uint8_t size = bytes[offset], type = bytes[offset + 1];
    if (size < 2 || offset + size > length) break;
    if (type == TUSB_DESC_INTERFACE && size >= sizeof(tusb_desc_interface_t)) {
      const auto *itf = reinterpret_cast<const tusb_desc_interface_t *>(bytes + offset);
      hubInterface = itf->bInterfaceClass == TUSB_CLASS_HUB;
    } else if (hubInterface && type == TUSB_DESC_ENDPOINT && size >= sizeof(tusb_desc_endpoint_t)) {
      const auto *ep = reinterpret_cast<const tusb_desc_endpoint_t *>(bytes + offset);
      if ((ep->bEndpointAddress & 0x80) && ep->bmAttributes.xfer == TUSB_XFER_INTERRUPT)
        hub.endpoint = ep->bEndpointAddress;
    }
    offset += size;
  }
}

inline void checkFromHostTask(void *) {
  uint8_t busyHubEndpoints[CFG_TUH_HUB] = {};
  for (uint8_t i = 0; i < CFG_TUH_HUB; ++i) {
    auto &hub = hubs[i];
    const uint8_t address = CFG_TUH_DEVICE_MAX + i + 1;
    if (!hub.endpoint || !tuh_mounted(address)) continue;
    ++hub.checks;
    hub.busy = usbh_edpt_busy(address, hub.endpoint);
    if (hub.busy) {
      busyHubEndpoints[i] = hub.endpoint;
      hub.idleSince = 0;
      continue;
    }
    const uint32_t now = millis();
    if (hub.idleSince == 0) {
      hub.idleSince = now;
      continue;
    }
    // Hub status polls are intentionally idle while a port-change control
    // request is being handled. Allow that sequence to finish before recovery.
    if (now - hub.idleSince < 1000 || usbh_edpt_busy(address, 0)) continue;
    hub.idleSince = now;
    ++hub.retries;
    if (hub_edpt_status_xfer(address)) ++hub.rearmed;
  }
  pmusb::captureFromHostTask(busyHubEndpoints);
  __atomic_store_n(&pending, false, __ATOMIC_RELEASE);
}

inline void tick(uint32_t now) {
  if (int32_t(now - nextCheck) < 0 || __atomic_exchange_n(&pending, true, __ATOMIC_ACQ_REL)) return;
  nextCheck = now + 25;
  usbh_defer_func(checkFromHostTask, nullptr, false);
}

inline void printStatus() {
  for (uint8_t i = 0; i < CFG_TUH_HUB; ++i) {
    const auto &hub = hubs[i];
    if (!hub.endpoint) continue;
    Serial.printf("PM1 HUB addr=%u endpoint=%02x busy=%u checks=%lu retries=%lu rearmed=%lu\n",
                  unsigned(CFG_TUH_DEVICE_MAX + i + 1), unsigned(hub.endpoint), unsigned(hub.busy),
                  static_cast<unsigned long>(hub.checks), static_cast<unsigned long>(hub.retries),
                  static_cast<unsigned long>(hub.rearmed));
  }
}
}
