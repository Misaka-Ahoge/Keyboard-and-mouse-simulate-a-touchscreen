#pragma once
#include <USBHostHIDMouse.h>
#include "MouseReport.h"

// Copy in the USB worker. Printing is deferred to the diagnostic command.
class MouseInput : public USBHostHIDMouse {
  struct Sample { uint8_t length; uint8_t bytes[24]; };
  Sample samples[8] = {};
  uint8_t descriptor[512] = {};
  uint16_t descriptorSize = 0;
  uint32_t captured = 0;
  pm::MouseReportMap reportMap;
  pm::MouseReport queue[32] = {};
  uint8_t head = 0, tail = 0;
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
    head = tail = 0;
    reportMap = candidate;
    portEXIT_CRITICAL(&mux);
    return true;
  }
  void onReport(uint8_t address, uint8_t index, const uint8_t *data, uint16_t length) override {
    pm::MouseReport decoded;
    const bool valid = reportMap.decode(data, length, decoded);
    portENTER_CRITICAL(&mux);
    Sample &sample = samples[captured % 8];
    sample.length = min(length, uint16_t(sizeof(sample.bytes)));
    memcpy(sample.bytes, data, sample.length);
    ++captured;
    if (valid) {
      const uint8_t next = (head + 1) % 32;
      if (next != tail) { queue[head] = decoded; head = next; }
    }
    portEXIT_CRITICAL(&mux);
  }
  void onUnmount(uint8_t address, uint8_t index) override {
    USBHostHIDMouse::onUnmount(address, index);
    portENTER_CRITICAL(&mux);
    head = tail = 0;
    portEXIT_CRITICAL(&mux);
  }
  void setReportCallback(USBHostHIDMouseReportCb cb, void *arg = nullptr) {
    callback = cb; callbackArg = arg;
  }
  void dispatchReportCallback() override {
    for (;;) {
      pm::MouseReport event;
      portENTER_CRITICAL(&mux);
      const bool available = tail != head;
      if (available) { event = queue[tail]; tail = (tail + 1) % 32; }
      portEXIT_CRITICAL(&mux);
      if (!available) return;
      if (callback) callback(event.x, event.y, event.buttons, event.wheel, callbackArg);
    }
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
    Serial.printf("PM1 MOUSE descriptor=");
    for (uint16_t i = 0; i < size; ++i) Serial.printf("%02x", unsigned(desc[i]));
    Serial.printf(" raw_reports=%lu\n", static_cast<unsigned long>(total));
    for (uint32_t n = total > 8 ? total - 8 : 0; n < total; ++n) {
      const Sample &sample = snapshot[n % 8];
      Serial.printf("PM1 RAW ");
      for (uint8_t i = 0; i < sample.length; ++i) Serial.printf("%02x", unsigned(sample.bytes[i]));
      Serial.println();
    }
  }
};
