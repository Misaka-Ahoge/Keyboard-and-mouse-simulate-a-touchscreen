#pragma once
#include <Arduino.h>

namespace pm {
constexpr uint32_t PcBaud = 460800, LinkBaud = 921600;
constexpr int Rx = 17, Tx = 18;
constexpr uint32_t Heartbeat = 50, Timeout = 300;
constexpr size_t Max = 384;
constexpr size_t CameraStartBytes = 8;
constexpr size_t MaxSavedProfile = Max + CameraStartBytes;
enum : uint8_t { PC = 'P', Local = 'L', Touch = 'T', Clear = 'X', Keyboard = 'K', Mouse = 'M', Config = 'C', Ack = 'A' };

inline uint8_t crcByte(uint8_t crc, uint8_t byte) {
  crc ^= byte;
  for (int i = 0; i < 8; ++i) crc = (crc & 128) ? (crc << 1) ^ 7 : crc << 1;
  return crc;
}

inline void send(Stream &out, uint8_t type, const uint8_t *data = nullptr, size_t len = 0) {
  uint8_t frame[2 * (Max + 2) + 2];
  size_t n = 0;
  frame[n++] = 0x7e;
  auto stuff = [&](uint8_t b) {
    if (b == 0x7d || b == 0x7e) { frame[n++] = 0x7d; b ^= 0x20; }
    frame[n++] = b;
  };
  uint8_t crc = crcByte(0, type);
  stuff(type);
  for (size_t i = 0; i < len; ++i) { stuff(data[i]); crc = crcByte(crc, data[i]); }
  stuff(crc);
  frame[n++] = 0x7e;
  out.write(frame, n);
}

class Reader {
  uint8_t bytes[Max + 2];
  size_t n = 0;
  bool in = false, escaped = false;
public:
  template<class Handler> void read(Stream &port, Handler handler) {
    for (int budget = 0; budget < 2048 && port.available(); ++budget) {
      uint8_t b = port.read();
      if (b == 0x7e) {
        if (in && !escaped && n >= 2) {
          uint8_t crc = 0;
          for (size_t i = 0; i + 1 < n; ++i) crc = crcByte(crc, bytes[i]);
          if (crc == bytes[n - 1]) handler(bytes[0], bytes + 1, n - 2);
        }
        in = true; escaped = false; n = 0;
      } else if (in) {
        if (!escaped && b == 0x7d) { escaped = true; continue; }
        if (n == sizeof(bytes)) { in = false; continue; }
        bytes[n++] = escaped ? b ^ 0x20 : b;
        escaped = false;
      }
    }
  }
};
inline uint16_t u16(const uint8_t *p) { return p[0] | (uint16_t(p[1]) << 8); }
inline void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
}
