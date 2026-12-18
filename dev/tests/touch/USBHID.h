#pragma once
bool ready = true;
struct USBHIDDevice {
  virtual uint16_t _onGetDescriptor(uint8_t*) = 0;
  virtual uint16_t _onGetFeature(uint8_t,uint8_t*,uint16_t) = 0;
};
struct USBHID {
  static void addDevice(USBHIDDevice*, size_t) {}
  bool ready() { return ::ready; }
  void begin() {}
};
