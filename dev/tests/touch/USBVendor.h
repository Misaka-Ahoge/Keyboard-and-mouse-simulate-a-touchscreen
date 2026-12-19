#pragma once
#include <deque>
struct USBVendor {
  std::deque<uint8_t> rx;
  bool active = true;
  bool busy = false;
  std::vector<std::array<uint8_t,16>> sent;
  // A 64-byte FIFO cannot arm the next 64-byte OUT transfer until drained.
  bool hostWrite(const uint8_t *data, size_t n) {
    if (!active || !rx.empty() || n > 64) return false;
    rx.assign(data, data + n);
    return true;
  }
};

extern USBVendor cursorPort;
inline bool tud_vendor_mounted() { return cursorPort.active; }
inline uint32_t tud_vendor_available() { return uint32_t(cursorPort.rx.size()); }
inline uint32_t tud_vendor_read(void *buffer, uint32_t size) {
  auto &rx = cursorPort.rx;
  uint32_t count = 0;
  while (!rx.empty() && count < size) {
    static_cast<uint8_t *>(buffer)[count++] = rx.front();
    rx.pop_front();
  }
  return count;
}
inline uint32_t tud_vendor_write_available() { return cursorPort.busy ? 8 : 64; }
inline uint32_t tud_vendor_write(const void *data, uint32_t n) {
  assert(n == 16 && cursorPort.active && n <= tud_vendor_write_available());
  cursorPort.sent.emplace_back();
  memcpy(cursorPort.sent.back().data(), data, n);
  return n;
}
inline uint32_t tud_vendor_write_flush() { return 16; }
