#pragma once
#include <Preferences.h>
#include "WireLink.h"

// The USB identity belongs to this board, independent of any saved layout.
namespace usbIdentity {
constexpr size_t commandSize = 8;
constexpr uint32_t defaultPair = 0x222a0001;  // ILITEK
constexpr uint32_t originalPair = 0x303a1001;

inline bool supported(uint32_t pair) {
  return pair == defaultPair || pair == 0x0dfc0100 || pair == 0x0eef480d || pair == originalPair;
}

inline uint32_t load() {
  Preferences settings;
  if (!settings.begin("pm2-usb", false)) return originalPair;
  uint32_t pair = settings.getUInt("vidpid", defaultPair);
  settings.end();
  return supported(pair) ? pair : originalPair;
}

inline bool save(const uint8_t *p, size_t size) {
  if (size != commandSize || memcmp(p, "USB\x01", 4)) return false;
  const uint32_t pair = (uint32_t(pm::u16(p + 4)) << 16) | pm::u16(p + 6);
  if (!supported(pair)) return false;
  Preferences settings;
  if (!settings.begin("pm2-usb", false)) return false;
  const bool ok = settings.putUInt("vidpid", pair) == sizeof(pair) &&
                  settings.getUInt("vidpid", 0) == pair;
  settings.end();
  return ok;
}
}
