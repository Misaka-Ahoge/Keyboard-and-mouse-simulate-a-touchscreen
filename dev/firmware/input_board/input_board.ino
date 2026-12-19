#include <Arduino.h>
#include <USBHost.h>
#include <USBHostHIDKeyboard.h>
#include <USBHostHIDMouse.h>
#include <USBHostHID.h>
#include <tusb.h>
#include <host/hcd.h>
#include <esp_attr.h>
#include <esp_system.h>
#include "KeyboardState.h"
#include "KeyboardInput.h"
#include "MouseInput.h"
#include "WireLink.h"
#include "HubHotplug.h"

constexpr size_t KeyboardSlots = 4;
KeyboardInput keyboards[KeyboardSlots];
pm::KeyboardReport keyboardStates[KeyboardSlots] = {};
MouseInput mouse;
pm::Reader pcReader, boardReader;
HardwareSerial &boardUart = Serial1;
uint8_t keys[7] = {}, mouseButtons = 0;
uint32_t lastPc = 0, lastMode = 0, lastSnapshot = 0;
bool pcMode = false, hostReady = false;
bool hadKeyboard[KeyboardSlots] = {};
bool hadAnyKeyboard = false, hadMouse = false;
uint32_t keyboardReports = 0, mouseReports = 0;
uint32_t keyboardSlotReports[KeyboardSlots] = {};

constexpr char BuildVersion[] = "PM1 BUILD 1.3.14-usb-rx";
struct RecoveryRecord {
  uint32_t signature, count, stallMs, haltMask, rxFault;
};
constexpr uint32_t RecoverySignature = 0x504d5232;
RTC_NOINIT_ATTR static RecoveryRecord recovery;

void printRecovery() {
  if (recovery.signature != RecoverySignature) return;
  Serial.printf("PM1 USB_RECOVERY count=%lu reason=%s stable_ms=%lu halt_mask=%02lx\n",
                static_cast<unsigned long>(recovery.count), recovery.rxFault ? "rx_fifo_blocked" : "stuck_host_channels",
                static_cast<unsigned long>(recovery.stallMs),
                static_cast<unsigned long>(recovery.haltMask));
}

struct UsbProbe {
  uint16_t vid, pid;
  uint8_t deviceClass, configsSeen, interfaces, upstreamHub, upstreamPort;
  bool seen;
  pmhub::HidEndpoints endpoints;
};
// TinyUSB assigns hub addresses above the normal device address range.
UsbProbe usbProbes[CFG_TUH_DEVICE_MAX + CFG_TUH_HUB + 1] = {};
uint32_t usbAttaches = 0, usbRemoves = 0;

extern "C" void IRAM_ATTR tuh_event_hook_cb(uint8_t, uint32_t eventId, bool) {
  pmusb::event(eventId);
  if (eventId == HCD_EVENT_DEVICE_ATTACH) __atomic_fetch_add(&usbAttaches, 1, __ATOMIC_RELAXED);
  if (eventId == HCD_EVENT_DEVICE_REMOVE) __atomic_fetch_add(&usbRemoves, 1, __ATOMIC_RELAXED);
}

extern "C" void tuh_enum_descriptor_device_cb(uint8_t address, const tusb_desc_device_t *desc) {
  if (address >= sizeof(usbProbes) / sizeof(usbProbes[0])) return;
  tuh_bus_info_t bus = {};
  tuh_bus_info_get(address, &bus);
  usbProbes[address] = {desc->idVendor, desc->idProduct, desc->bDeviceClass,
                        0, 0, bus.hub_addr, bus.hub_port, true};
}

extern "C" bool tuh_enum_descriptor_configuration_cb(uint8_t address, uint8_t,
                                                     const tusb_desc_configuration_t *desc) {
  pmhub::observeConfiguration(address, desc);
  if (address < sizeof(usbProbes) / sizeof(usbProbes[0])) {
    ++usbProbes[address].configsSeen;
    usbProbes[address].interfaces = desc->bNumInterfaces;
    usbProbes[address].endpoints.parse(desc);
  }
  return true;
}

void printInputStats(const char *kind, unsigned slot, const pm::InputStats &stats) {
  const uint32_t now = millis();
  Serial.printf("PM1 %s slot=%u rx=%lu valid=%lu rejected=%lu overflow=%lu pending=%u rx_age_ms=%ld valid_age_ms=%ld\n",
                kind, slot, static_cast<unsigned long>(stats.received), static_cast<unsigned long>(stats.accepted),
                static_cast<unsigned long>(stats.rejected), static_cast<unsigned long>(stats.overflows),
                unsigned(stats.pending), stats.received ? long(now - stats.lastReceived) : -1L,
                stats.accepted ? long(now - stats.lastAccepted) : -1L);
}

void reportStatus() {
  Serial.println(BuildVersion);
  const auto usb = pmusb::snapshot();
  pmusb::printStatus(usb);
  printRecovery();
  Serial.printf("PM1 SYSTEM reset=%u heap_free=%u heap_min=%u\n", unsigned(esp_reset_reason()),
                unsigned(ESP.getFreeHeap()), unsigned(ESP.getMinFreeHeap()));
  pmhub::printStatus();
  mouse.printProbe();
  printInputStats("MOUSE", 0, mouse.stats());
  Serial.printf("PM1 mode=%s host=%s keyboard=%u mouse=%u key_reports=%lu mouse_reports=%lu\n",
                pcMode ? "PC" : "LOCAL", hostReady ? "OK" : "FAIL",
                unsigned(hadAnyKeyboard), unsigned(hadMouse),
                static_cast<unsigned long>(keyboardReports), static_cast<unsigned long>(mouseReports));
  Serial.printf("PM1 USB attach=%lu remove=%lu\n",
                static_cast<unsigned long>(__atomic_load_n(&usbAttaches, __ATOMIC_RELAXED)),
                static_cast<unsigned long>(__atomic_load_n(&usbRemoves, __ATOMIC_RELAXED)));
  for (size_t i = 0; i < KeyboardSlots; ++i) {
    Serial.printf("PM1 KBD slot=%u mounted=%u addr=%u index=%u reports=%lu modifiers=%02x keys=%02x,%02x,%02x,%02x,%02x,%02x\n",
                  unsigned(i), unsigned(keyboards[i].mounted()), unsigned(keyboards[i].devAddr()),
                  unsigned(keyboards[i].interfaceIndex()), static_cast<unsigned long>(keyboardSlotReports[i]),
                  unsigned(keyboardStates[i].modifiers), unsigned(keyboardStates[i].codes[0]),
                  unsigned(keyboardStates[i].codes[1]), unsigned(keyboardStates[i].codes[2]),
                  unsigned(keyboardStates[i].codes[3]), unsigned(keyboardStates[i].codes[4]),
                  unsigned(keyboardStates[i].codes[5]));
    printInputStats("KBD", unsigned(i), keyboards[i].stats());
  }
  for (uint8_t address = 1; address < sizeof(usbProbes) / sizeof(usbProbes[0]); ++address) {
    const UsbProbe &probe = usbProbes[address];
    if (!probe.seen && !probe.configsSeen) continue;
    const bool mounted = usb.devices[address].mounted;
    const unsigned hidCount = usb.devices[address].hidCount;
    Serial.printf("PM1 USB addr=%u parent=%u port=%u descriptor=%u vid=%04x pid=%04x class=%02x cfg=%u ifaces=%u mounted=%u hid=%u\n",
                  unsigned(address), unsigned(probe.upstreamHub), unsigned(probe.upstreamPort),
                  unsigned(probe.seen), unsigned(probe.vid), unsigned(probe.pid), unsigned(probe.deviceClass),
                  unsigned(probe.configsSeen), unsigned(probe.interfaces), unsigned(mounted), hidCount);
    Serial.printf("PM1 USB_CONTROL addr=%u busy=%u\n", unsigned(address), unsigned(usb.devices[address].controlBusy));
    for (unsigned i = 0; i < usb.hidUsed; ++i) {
      const auto &hid = usb.hid[i];
      if (hid.address != address) continue;
      Serial.printf("PM1 USB HID addr=%u index=%u number=%u protocol=%u ready=%u in_ep=%02x\n",
                    unsigned(address), unsigned(hid.index), unsigned(hid.number),
                    unsigned(hid.protocol), unsigned(hid.ready), unsigned(probe.endpoints.input(hid.number)));
    }
  }
}

void sendKeyboard() { pm::send(boardUart, pm::Keyboard, keys, sizeof(keys)); }
void sendMouse(int16_t x, int16_t y) {
  uint8_t msg[5] = {mouseButtons};
  pm::put16(msg + 1, x); pm::put16(msg + 3, y);
  pm::send(boardUart, pm::Mouse, msg, sizeof(msg));
}

// Keep USBHOST_HID_XFER_ABORT disabled. Never cancel individual HID polls.
void recoverStalledUsb() {
  uint32_t haltMask = 0;
  bool rxFault = false;
  const uint32_t stalledFor = pmusb::confirmedStall(haltMask, rxFault);
  if (!stalledFor) return;

  for (auto &state : keyboardStates) state = {};
  memset(keys, 0, sizeof(keys));
  mouseButtons = 0;
  pm::send(boardUart, pm::Clear);
  sendKeyboard();
  sendMouse(0, 0);
  boardUart.flush(true);

  const uint32_t count = recovery.signature == RecoverySignature ? recovery.count : 0;
  recovery = {RecoverySignature, count + 1, stalledFor, haltMask, uint32_t(rxFault)};
  esp_restart();
}

void onKeys(uint8_t modifiers, const uint8_t codes[6], void *arg) {
  ++keyboardReports;
  auto *state = static_cast<pm::KeyboardReport *>(arg);
  ++keyboardSlotReports[state - keyboardStates];
  state->modifiers = modifiers;
  memcpy(state->codes, codes, sizeof(state->codes));
  const pm::KeyboardReport merged = pm::mergeKeyboardReports(keyboardStates);
  keys[0] = merged.modifiers;
  memcpy(keys + 1, merged.codes, sizeof(merged.codes));
  if (!pcMode) sendKeyboard();
}

void onMouse(int16_t x, int16_t y, uint8_t buttons, int8_t wheel, void *) {
  ++mouseReports;
  bool changed = mouseButtons != buttons;
  mouseButtons = buttons;
  if (!pcMode && (changed || x || y)) sendMouse(x, y);
  if (!pcMode && wheel) {
    const uint8_t value = uint8_t(wheel);
    pm::send(boardUart, pm::Wheel, &value, 1);
  }
  mouse.clear();
}

void setup() {
  Serial.setRxBufferSize(2048);
  // A full diagnostic dump is several KB. Queue it without blocking HID dispatch.
  Serial.setTxBufferSize(8192);
  Serial.begin(pm::PcBaud);
  const esp_reset_reason_t reason = esp_reset_reason();
  if (reason == ESP_RST_POWERON || reason == ESP_RST_BROWNOUT) recovery = {};
  printRecovery();
  boardUart.setRxBufferSize(2048);
  boardUart.begin(pm::LinkBaud, SERIAL_8N1, pm::Rx, pm::Tx);
  for (size_t i = 0; i < KeyboardSlots; ++i) {
    USBHostHID.addDevice(&keyboards[i]);
    // Some keyboards/hubs freeze when the host writes Caps/Num/Scroll LED state.
    // Keep lock-key input reports enabled, but never send automatic LED output reports.
    keyboards[i].setLockHandling(false);
    keyboards[i].setNotifyOnChangeOnly(true);
    keyboards[i].setReportCallback(onKeys, &keyboardStates[i]);
  }
  mouse.registerWithHost();
  mouse.setReportCallback(onMouse, nullptr);
  // begin() allocates the DWC2 interrupt here. Keep the worker on that CPU
  // so updates to the interrupt mask cannot overlap across cores.
  pmusb::initCore = xPortGetCoreID();
  USBHost.setCore(pmusb::initCore);
  hostReady = USBHost.begin();
}

void loop() {
  pcReader.read(Serial, [](uint8_t type, const uint8_t *data, size_t n) {
    if (type == pm::PC && n == 0) {
      lastPc = millis();
      if (!pcMode) pm::send(boardUart, pm::PC);
      pcMode = true;
    } else if (type == 'D' && n == 0 && !pcMode) {
      reportStatus();
    } else if (pcMode && ((type == pm::Touch && n == 6) || (type == pm::Clear && n == 0) ||
                         (type == pm::Config && n <= pm::Max))) {
      pm::send(boardUart, type, data, n);
    }
  });
  boardReader.read(boardUart, [](uint8_t type, const uint8_t *data, size_t n) {
    if (pcMode && type == pm::Ack && n == 1) pm::send(Serial, type, data, n);
  });
  const uint32_t now = millis();
  if (pcMode && now - lastPc >= pm::Timeout) {
    pcMode = false;
    pm::send(boardUart, pm::Local);
    sendKeyboard();
    sendMouse(0, 0);
  }
  if (now - lastMode >= pm::Heartbeat) {
    lastMode = now;
    pm::send(boardUart, pcMode ? pm::PC : pm::Local);
  }
  if (hostReady) {
    USBHost.task();
    pmhub::tick(now);
    bool anyKeyboard = false;
    for (size_t i = 0; i < KeyboardSlots; ++i) {
      const bool mounted = keyboards[i].mounted();
      if (!mounted && hadKeyboard[i]) {
        keyboardStates[i] = {};
        const pm::KeyboardReport merged = pm::mergeKeyboardReports(keyboardStates);
        keys[0] = merged.modifiers;
        memcpy(keys + 1, merged.codes, sizeof(merged.codes));
        if (!pcMode) sendKeyboard();
      }
      hadKeyboard[i] = mounted;
      anyKeyboard |= mounted;
    }
    hadAnyKeyboard = anyKeyboard;
    bool m = mouse.mounted();
    if (!m && hadMouse) {
      mouseButtons = 0;
      if (!pcMode) sendMouse(0, 0);
    }
    hadMouse = m;
    if (!pcMode) recoverStalledUsb();
  }
  if (!pcMode && now - lastSnapshot >= 100) {
    lastSnapshot = now;
    sendKeyboard();
    sendMouse(0, 0);
  }
  delay(1);
}
