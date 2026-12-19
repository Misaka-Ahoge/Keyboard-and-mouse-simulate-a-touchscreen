#pragma once
#include <tusb.h>

// 16-byte bulk frames. Every new Android connection chooses a session ID so
// stale reports queued in TinyUSB cannot bring back an old cursor.
class CursorUsb {
 public:
  struct Screen { uint16_t width, height; uint8_t rotation; };

 private:
  uint32_t rxBytes = 0, rxFrames = 0, txFrames = 0;
  Screen geometry = {};
  uint32_t screenAt = 0, session = 0;
  uint8_t input[16] = {}, used = 0;
  bool acknowledged = false;
  uint16_t generation = 0;

  static uint8_t check(const uint8_t *p) {
    uint8_t sum = 0;
    for (int i = 0; i < 15; ++i) sum ^= p[i];
    return sum;
  }

  bool accept() {
    if (input[0] != 'P' || input[1] != 'M' || input[2] != 2 ||
        input[3] > 2 || check(input) != input[15]) return false;
    uint32_t id;
    memcpy(&id, input + 4, 4);
    if (input[3] == 2) {
      if (id == session) close();
      return true;
    }
    Screen next = {pm::u16(input+9), pm::u16(input+11), input[8]};
    if (!next.width || !next.height || next.rotation > 3) return false;
    if (session != id) { session = id; ++generation; }
    geometry = next;
    screenAt = millis();
    acknowledged = input[3] == 1 && pm::u16(input+13) == generation;
    return true;
  }

 public:
  void printStatus() const {
    Serial.printf("PM2 CURSOR_USB mounted=%u rx_bytes=%lu rx_frames=%lu tx_frames=%lu ack=%u\n",
                  unsigned(tud_vendor_mounted()), (unsigned long)rxBytes, (unsigned long)rxFrames,
                  (unsigned long)txFrames, unsigned(ready()));
  }
  Screen screen() const {
    return tud_vendor_mounted() && millis() - screenAt < 5000 ? geometry : Screen{};
  }
  void invalidate() { ++generation; acknowledged = false; }
  bool ready() const { return acknowledged && millis() - screenAt < 800 && screen().width; }
  uint16_t syncGeneration() const { return generation; }
  void close() { geometry = {}; used = 0; invalidate(); }

  bool send(uint16_t x, uint16_t y, bool down, uint8_t rotation, bool visible) {
    uint8_t packet[16] = {'P','C',2,uint8_t((visible ? 1 : 0) | (down ? 2 : 0))};
    memcpy(packet + 4, &session, 4);
    packet[8] = rotation;
    pm::put16(packet + 9, x);
    pm::put16(packet + 11, y);
    pm::put16(packet + 13, generation);
    packet[15] = check(packet);
    if (!tud_vendor_mounted() || tud_vendor_write_available() < sizeof(packet)) return false;
    if (tud_vendor_write(packet, sizeof(packet)) != sizeof(packet)) return false;
    tud_vendor_write_flush();
    ++txFrames;
    return true;
  }

  bool tick() {
    if (!tud_vendor_mounted()) {
      if (geometry.width || used) close();
      return false;
    }
    if (geometry.width && millis() - screenAt >= 5000) close();
    bool received = false;
    // Arduino-ESP32 3.3.12's one-argument RX callback is not called by
    // TinyUSB's three-argument hook. Drain the FIFO here to rearm bulk OUT.
    uint8_t chunk[64];
    for (int i = 0; i < 2 && tud_vendor_available(); ++i) {
      const uint32_t count = tud_vendor_read(chunk, sizeof(chunk));
      if (!count) break;
      rxBytes += count;
      for (uint32_t j = 0; j < count; ++j) {
        input[used++] = chunk[j];
        if (used < sizeof(input)) continue;
        if (accept()) { ++rxFrames; received = true; used = 0; }
        else { memmove(input, input + 1, sizeof(input) - 1); --used; }
      }
    }
    return received;
  }
};
