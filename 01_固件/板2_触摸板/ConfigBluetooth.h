#pragma once
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include "WireLink.h"

// BOOT held for 2 seconds opens a 90-second configuration window.
// A second, short press commits a completed transfer. BLE never handles HID input.
class ConfigBluetooth : public BLECharacteristicCallbacks, public BLEServerCallbacks {
  static constexpr char Service[] = "3a1d0080-a002-4e58-b127-41811ba67308";
  static constexpr char Data[] = "3a1d0081-a002-4e58-b127-41811ba67308";
  static constexpr char Status[] = "3a1d0082-a002-4e58-b127-41811ba67308";
  static constexpr char CursorService[] = "3a1d0090-a002-4e58-b127-41811ba67308";
  static constexpr char CursorData[] = "3a1d0091-a002-4e58-b127-41811ba67308";
  static constexpr char CursorScreen[] = "3a1d0092-a002-4e58-b127-41811ba67308";
  enum : uint8_t { Idle, Receiving, Confirm, Saved, Rejected, Closed, Saving };
  BLEServer *server = nullptr;
  BLECharacteristic *status = nullptr;
  BLECharacteristic *cursor = nullptr, *screen = nullptr;
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  bool enabled = false, held = false, longPress = false, connected = false;
  bool reconnect = false, confirmedRelease = false, cursorOpen = false;
  uint32_t pressedAt = 0, deadline = 0;
  uint16_t link = 0, expected = 0, used = 0;
  uint8_t state = Closed, checksum = 0, data[pm::MaxSavedProfile] = {};
  uint8_t sequence = 0;

 public:
  struct Screen { uint16_t width, height; uint8_t rotation; };

 private:
  Screen geometry = {};
  uint32_t screenAt = 0;

  bool prepare() {
    if (!server) {
      BLEDevice::init("Phone Mirror #2");
      if (!BLEDevice::getInitialized()) return false;
      server = BLEDevice::createServer();
      server->setCallbacks(this);
      auto *service = server->createService(Service);
      service->createCharacteristic(Data, BLECharacteristic::PROPERTY_WRITE)->setCallbacks(this);
      status = service->createCharacteristic(Status, BLECharacteristic::PROPERTY_READ);
      status->setCallbacks(this);
      service->start();
      auto *extra = server->createService(CursorService);
      cursor = extra->createCharacteristic(CursorData, BLECharacteristic::PROPERTY_NOTIFY);
      cursor->addDescriptor(new BLE2902());
      screen = extra->createCharacteristic(CursorScreen, BLECharacteristic::PROPERTY_WRITE_NR);
      screen->setCallbacks(this);
      extra->start();
    }
    return true;
  }

  bool advertiseService(const char *uuid) {
    BLEAdvertisementData primary;
    primary.setFlags(ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT);
    primary.setCompleteServices(BLEUUID(uuid));
    auto *advertising = BLEDevice::getAdvertising();
    return advertising->setAdvertisementData(primary) && advertising->start();
  }

  void start() {
    if (!prepare()) return;
    closeCursor();
    const bool waitingForDisconnect = server->getConnectedCount() != 0;
    portENTER_CRITICAL(&mux);
    enabled = true; reconnect = waitingForDisconnect; state = Idle; used = expected = 0;
    portEXIT_CRITICAL(&mux);
    deadline = millis() + 90000;
    if (!waitingForDisconnect) advertiseService(Service);
  }

  void stop() {
    portENTER_CRITICAL(&mux);
    enabled = false; reconnect = false; state = Closed;
    bool close = connected;
    auto id = link;
    portEXIT_CRITICAL(&mux);
    BLEDevice::stopAdvertising();
    if (close) server->disconnect(id);
  }

  void commit(bool (*save)(const uint8_t *, size_t)) {
    portENTER_CRITICAL(&mux);
    const bool ready = enabled && connected && state == Confirm;
    if (ready) state = Saving;
    portEXIT_CRITICAL(&mux);
    if (!ready) return;
    bool ok = save(data, used);
    portENTER_CRITICAL(&mux);
    if (enabled) state = ok ? Saved : Rejected;
    portEXIT_CRITICAL(&mux);
  }

 public:
  bool openCursor() {
    portENTER_CRITICAL(&mux);
    bool alreadyOpen = cursorOpen;
    bool busy = enabled || connected;
    portEXIT_CRITICAL(&mux);
    if (alreadyOpen) return true;
    if (busy || !prepare()) return false;
    portENTER_CRITICAL(&mux);
    cursorOpen = true;
    geometry = {};
    portEXIT_CRITICAL(&mux);
    if (advertiseService(CursorService)) return true;
    closeCursor();
    return false;
  }

  void closeCursor() {
    portENTER_CRITICAL(&mux);
    bool open = cursorOpen;
    cursorOpen = false;
    geometry = {};
    bool close = open && connected;
    auto id = link;
    portEXIT_CRITICAL(&mux);
    if (!open) return;
    if (close) server->disconnect(id);
    else BLEDevice::stopAdvertising();
  }

  Screen cursorScreen() {
    uint32_t now = millis();
    portENTER_CRITICAL(&mux);
    Screen result = cursorOpen && connected && now - screenAt < 500 ? geometry : Screen{};
    portEXIT_CRITICAL(&mux);
    return result;
  }

  void notifyCursor(uint16_t x, uint16_t y, bool down, uint8_t rotation, bool visible) {
    uint8_t packet[] = {1, sequence++, uint8_t(x), uint8_t(x >> 8), uint8_t(y), uint8_t(y >> 8),
                        uint8_t(down), uint8_t(visible), rotation};
    cursor->setValue(packet, sizeof(packet));
    cursor->notify();
  }

  void onConnect(BLEServer *linkServer) override {
    portENTER_CRITICAL(&mux);
    connected = true; link = linkServer->getConnId();
    portEXIT_CRITICAL(&mux);
  }
  void onDisconnect(BLEServer *) override {
    portENTER_CRITICAL(&mux);
    connected = false; confirmedRelease = false;
    cursorOpen = false;
    geometry = {};
    if (state == Saved || state == Saving) { enabled = false; state = Closed; }
    else { reconnect = enabled; state = enabled ? Idle : Closed; used = expected = 0; }
    portEXIT_CRITICAL(&mux);
  }
  void onRead(BLECharacteristic *c) override {
    portENTER_CRITICAL(&mux);
    uint8_t result = state;
    portEXIT_CRITICAL(&mux);
    c->setValue(&result, 1);
  }
  void onWrite(BLECharacteristic *c) override {
    auto value = c->getValue();
    auto *p = reinterpret_cast<const uint8_t *>(value.c_str());
    size_t n = value.length();
    if (c == screen) {
      if (n != 6 || p[0] != 1 || p[1] > 3) return;
      Screen next = {pm::u16(p + 2), pm::u16(p + 4), p[1]};
      if (!next.width || !next.height) return;
      uint32_t now = millis();
      portENTER_CRITICAL(&mux);
      if (cursorOpen && connected) { geometry = next; screenAt = now; }
      portEXIT_CRITICAL(&mux);
      return;
    }
    portENTER_CRITICAL(&mux);
    if (enabled && connected && (state == Idle || state == Receiving || state == Rejected) && n >= 3) {
      uint16_t position = pm::u16(p + 1);
      if (p[0] == 1 && n == 4 && position >= 27 && position <= sizeof(data)) {
        expected = position; checksum = p[3]; used = 0; state = Receiving;
      } else if (p[0] == 2 && state == Receiving && n >= 4 && n <= 20 && position == used && n - 3 <= expected - used) {
        memcpy(data + used, p + 3, n - 3);
        used += n - 3;
        if (used == expected) {
          uint8_t crc = 0;
          for (size_t i = 0; i < used; ++i) crc = pm::crcByte(crc, data[i]);
          state = crc == checksum ? Confirm : Rejected;
        }
      } else state = Rejected;
    }
    portEXIT_CRITICAL(&mux);
  }
  void tick(bool (*save)(const uint8_t *, size_t)) {
    uint32_t now = millis();
    if (server) {
      portENTER_CRITICAL(&mux);
      bool expired = enabled && int32_t(now - deadline) >= 0;
      bool advertise = reconnect && enabled && !connected;
      portEXIT_CRITICAL(&mux);
      if (expired) stop();
      else if (advertise && !server->getConnectedCount()) {
        portENTER_CRITICAL(&mux);
        reconnect = false;
        portEXIT_CRITICAL(&mux);
        advertiseService(Service);
      }
    }
    bool down = digitalRead(0) == LOW;
    if (down && !held) {
      pressedAt = now; longPress = false;
      portENTER_CRITICAL(&mux);
      confirmedRelease = enabled && connected && state == Confirm;
      portEXIT_CRITICAL(&mux);
    }
    if (down && !longPress && now - pressedAt >= 2000) {
      longPress = true;
      portENTER_CRITICAL(&mux);
      const bool open = enabled, busy = connected && !cursorOpen;
      portEXIT_CRITICAL(&mux);
      if (!busy) {
        if (open) deadline = millis() + 90000;
        else start();
      }
    }
    if (!down && held && !longPress && now - pressedAt >= 30) {
      portENTER_CRITICAL(&mux);
      const bool confirm = confirmedRelease;
      confirmedRelease = false;
      portEXIT_CRITICAL(&mux);
      if (confirm) commit(save);
    }
    held = down;
  }
};

static ConfigBluetooth configBluetooth;
