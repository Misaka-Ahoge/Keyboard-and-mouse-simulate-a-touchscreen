#pragma once
struct USBDevice {
  uint16_t vid = 0, pid = 0;
  void VID(uint16_t value) { vid = value; }
  void PID(uint16_t value) { pid = value; }
  void productName(const char*) {}
  void firmwareVersion(int) {}
  void begin() {}
} USB;
