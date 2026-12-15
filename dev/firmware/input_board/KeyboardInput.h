#pragma once
#include <USBHostHIDKeyboard.h>
#include "KeyboardReport.h"
#include "InputQueue.h"

// Keep validated input and callback delivery in this project. The base driver's
// queue drops new events when full after marking them as already notified.
class KeyboardInput : public USBHostHIDKeyboard {
  pm::KeyboardReportMap reportMap;
  bool bootProtocol = false;
  pm::InputQueue<pm::KeyboardReport, 32> queue;
  pm::KeyboardReport last = {};
  bool lastValid = false;
  pm::InputStats counters;
  USBHostHIDKeyboardReportCb callback = nullptr;
  void *callbackArg = nullptr;
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
public:
  bool claim(uint8_t address, uint8_t index, uint8_t protocol,
             const uint8_t *descriptor, uint16_t length) override {
    if (protocol != HID_ITF_PROTOCOL_KEYBOARD) return false;
    const bool boot = tuh_hid_get_protocol(address, index) == HID_PROTOCOL_BOOT;
    pm::KeyboardReportMap candidate;
    if (!boot && !candidate.parse(descriptor, length)) return false;
    if (!USBHostHIDKeyboard::claim(address, index, protocol, descriptor, length)) return false;
    portENTER_CRITICAL(&mux);
    reportMap = candidate;
    bootProtocol = boot;
    counters = {};
    last = {};
    lastValid = false;
    queue.clear();
    // A rapid unplug/replug can happen entirely between two loop passes.
    // Deliver a clean baseline even when loop() never observed unmounted().
    queue.push({});
    portEXIT_CRITICAL(&mux);
    return true;
  }
  void onReport(uint8_t address, uint8_t index, const uint8_t *data, uint16_t length) override {
    if (!mounted() || !matches(address, index)) return;
    pm::KeyboardReport decoded;
    // Boot protocol has no Report ID, irrespective of the report descriptor.
    const auto result = bootProtocol
      ? (pm::decodeBootKeyboard(data, length, decoded) ? pm::KeyboardDecode::Accepted : pm::KeyboardDecode::Rejected)
      : reportMap.decode(data, length, decoded);
    const uint32_t now = millis();
    portENTER_CRITICAL(&mux);
    ++counters.received;
    counters.lastReceived = now;
    if (result == pm::KeyboardDecode::Rejected) {
      ++counters.rejected;
    } else if (result == pm::KeyboardDecode::Accepted) {
      ++counters.accepted;
      counters.lastAccepted = now;
      if (!notifyOnChangeOnly() || !lastValid || decoded.modifiers != last.modifiers ||
          memcmp(decoded.codes, last.codes, sizeof(last.codes))) {
        if (!queue.push(decoded)) ++counters.overflows;
        last = decoded;
        lastValid = true;
      }
    }
    portEXIT_CRITICAL(&mux);
  }
  void onUnmount(uint8_t address, uint8_t index) override {
    if (!matches(address, index)) return;
    USBHostHIDKeyboard::onUnmount(address, index);
    portENTER_CRITICAL(&mux);
    queue.clear();
    queue.push({});
    lastValid = false;
    portEXIT_CRITICAL(&mux);
  }
  void setReportCallback(USBHostHIDKeyboardReportCb cb, void *arg = nullptr) {
    callback = cb; callbackArg = arg;
  }
  void dispatchReportCallback() override {
    // A busy producer must not keep loop() here indefinitely and starve the
    // other interfaces, UART handling or heartbeat. Continue next loop pass.
    for (unsigned budget = 0; budget < 8; ++budget) {
      pm::KeyboardReport event;
      portENTER_CRITICAL(&mux);
      const bool available = queue.pop(event);
      portEXIT_CRITICAL(&mux);
      if (!available) return;
      if (callback) callback(event.modifiers, event.codes, callbackArg);
    }
  }
  pm::InputStats stats() {
    portENTER_CRITICAL(&mux);
    pm::InputStats result = counters;
    result.pending = queue.size();
    portEXIT_CRITICAL(&mux);
    return result;
  }
};
