#pragma once
#include <cstdint>
#include <cstring>
#include <mutex>
using portMUX_TYPE = std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(p) (p)->lock()
#define portEXIT_CRITICAL(p) (p)->unlock()
inline uint32_t testNow = 100;
inline uint32_t millis() { return testNow; }
using USBHostHIDKeyboardReportCb = void (*)(uint8_t, const uint8_t[6], void *);
#ifdef _MSC_VER
#define __ATOMIC_RELAXED 0
template<class T, class V> void __atomic_store_n(T *p, V value, int) { *p = T(value); }
template<class T> T __atomic_load_n(const T *p, int) { return *p; }
template<class T, class V> T __atomic_fetch_add(T *p, V value, int) { const T old = *p; *p += T(value); return old; }
#endif
constexpr uint8_t HID_ITF_PROTOCOL_KEYBOARD = 1;
constexpr uint8_t HID_PROTOCOL_BOOT = 0;
inline uint8_t testProtocol = 1;
inline uint8_t tuh_hid_get_protocol(uint8_t, uint8_t) { return testProtocol; }
class USBHostHIDKeyboard {
  bool connected = false;
  uint8_t bound_address = 0, bound_index = 0;
public:
  unsigned updates = 0;
  uint8_t last[8] = {};
  virtual ~USBHostHIDKeyboard() = default;
  virtual bool claim(uint8_t a, uint8_t i, uint8_t, const uint8_t *, uint16_t) {
    if (connected) return false;
    connected = true; bound_address = a; bound_index = i; return true;
  }
  virtual void onReport(uint8_t, uint8_t, const uint8_t *data, uint16_t length) {
    if (length == 8) { memcpy(last, data, 8); ++updates; }
  }
  virtual void onUnmount(uint8_t a, uint8_t i) { if (matches(a,i)) connected = false; }
  virtual void dispatchReportCallback() {}
  bool changeOnly = false;
  void setNotifyOnChangeOnly(bool value) { changeOnly = value; }
  bool notifyOnChangeOnly() const { return changeOnly; }
  bool mounted() const { return connected; }
  bool matches(uint8_t a, uint8_t i) const { return bound_address == a && bound_index == i; }
};
