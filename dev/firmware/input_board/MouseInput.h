#pragma once
#include <USBHostHIDMouse.h>
#include "MouseReport.h"
#include "InputQueue.h"

// Copy in the USB worker. Printing is deferred to the diagnostic command.
class MouseInput : public USBHostHIDMouse {
  struct Sample { uint8_t length; uint8_t bytes[24]; };
  Sample samples[8] = {};
  uint8_t descriptor[512] = {};
  uint16_t descriptorSize = 0;
  uint32_t captured = 0;
  pm::MouseReportMap reportMap;
  pm::InputQueue<pm::MouseReport, 64> queue;
  pm::InputStats counters;
  USBHostHIDMouseReportCb callback = nullptr;
  void *callbackArg = nullptr;
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
public:
  bool claim(uint8_t address, uint8_t index, uint8_t protocol, const uint8_t *desc, uint16_t length) override {
    pm::MouseReportMap candidate;
    if (!candidate.parse(desc, length)) return false;
    if (!USBHostHIDMouse::claim(address, index, protocol, desc, length)) return false;
    portENTER_CRITICAL(&mux);
    descriptorSize = min(length, uint16_t(sizeof(descriptor)));
    if (descriptorSize) memcpy(descriptor, desc, descriptorSize);
    captured = 0;
    queue.clear();
    queue.push({});
    counters = {};
    reportMap = candidate;
    portEXIT_CRITICAL(&mux);
    return true;
  }
  void onReport(uint8_t address, uint8_t index, const uint8_t *data, uint16_t length) override {
    if (!mounted() || !matches(address, index) || !data) return;
    pm::MouseReport decoded;
    const bool valid = reportMap.decode(data, length, decoded);
    const uint32_t now = millis();
    portENTER_CRITICAL(&mux);
    ++counters.received;
    counters.lastReceived = now;
    Sample &sample = samples[captured % 8];
    sample.length = uint8_t(min(length, uint16_t(sizeof(sample.bytes))));
    memcpy(sample.bytes, data, sample.length);
    ++captured;
    if (valid) {
      ++counters.accepted;
      counters.lastAccepted = now;
      if (!queue.push(decoded)) ++counters.overflows;
    } else ++counters.rejected;
    portEXIT_CRITICAL(&mux);
  }
  void onUnmount(uint8_t address, uint8_t index) override {
    if (!matches(address, index)) return;
    USBHostHIDMouse::onUnmount(address, index);
    portENTER_CRITICAL(&mux);
    queue.clear();
    queue.push({});
    portEXIT_CRITICAL(&mux);
  }
  void setReportCallback(USBHostHIDMouseReportCb cb, void *arg = nullptr) {
    callback = cb; callbackArg = arg;
  }
  void dispatchReportCallback() override {
    for (unsigned budget = 0; budget < 8; ++budget) {
      pm::MouseReport event;
      portENTER_CRITICAL(&mux);
      const bool available = queue.pop(event);
      portEXIT_CRITICAL(&mux);
      if (!available) return;
      if (callback) callback(event.x, event.y, event.buttons, event.wheel, callbackArg);
    }
  }
  pm::InputStats stats() {
    portENTER_CRITICAL(&mux);
    pm::InputStats result = counters;
    result.pending = queue.size();
    portEXIT_CRITICAL(&mux);
    return result;
  }
  void printProbe() {
    Sample snapshot[8];
    uint8_t desc[512];
    uint16_t size;
    uint32_t total;
    portENTER_CRITICAL(&mux);
    memcpy(snapshot, samples, sizeof(snapshot));
    memcpy(desc, descriptor, sizeof(desc));
    size = descriptorSize; total = captured;
    portEXIT_CRITICAL(&mux);
    char hex[2 * sizeof(desc) + 1];
    auto encode = [&](const uint8_t *bytes, unsigned n) {
      static constexpr char digits[] = "0123456789abcdef";
      for (unsigned i = 0; i < n; ++i) {
        hex[2*i] = digits[bytes[i] >> 4];
        hex[2*i+1] = digits[bytes[i] & 15];
      }
      hex[2*n] = 0;
      return hex;
    };
    Serial.printf("PM1 MOUSE descriptor=%s raw_reports=%lu\n", encode(desc, size), static_cast<unsigned long>(total));
    for (uint32_t n = total > 8 ? total - 8 : 0; n < total; ++n) {
      const Sample &sample = snapshot[n % 8];
      Serial.printf("PM1 RAW %s\n", encode(sample.bytes, sample.length));
    }
  }
};
