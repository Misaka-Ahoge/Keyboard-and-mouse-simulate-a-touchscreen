#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pm {
struct KeyboardReport {
  uint8_t modifiers = 0;
  uint8_t codes[6] = {};
};

// Keyboard/Keypad usages; the gaps are reserved. Modifier usages belong in
// the modifier bitmap even if a device includes them in its key array.
constexpr bool isKeyboardUsage(uint8_t code) {
  return (code >= 0x04 && code <= 0xa4) || (code >= 0xb0 && code <= 0xdd) || (code >= 0xe0 && code <= 0xe7);
}

inline bool decodeBootKeyboard(const uint8_t *data, size_t length, KeyboardReport &out) {
  if (!data || length != 8 || data[1] != 0) return false;
  KeyboardReport decoded{};
  decoded.modifiers = data[0];
  size_t count = 0;
  for (size_t i = 2; i < 8; ++i) {
    const uint8_t code = data[i];
    if (!code) continue;
    // ErrorRollOver/POSTFail/ErrorUndefined are not a new held-key state.
    if (!isKeyboardUsage(code)) return false;
    if (code >= 0xe0) { decoded.modifiers |= uint8_t(1u << (code - 0xe0)); continue; }
    size_t position = 0;
    while (position < count && decoded.codes[position] < code) ++position;
    if (position < count && decoded.codes[position] == code) continue;
    for (size_t j = count; j > position; --j) decoded.codes[j] = decoded.codes[j - 1];
    decoded.codes[position] = code;
    ++count;
  }
  out = decoded;
  return true;
}

// Keep each interface's held keys independent; an empty report only releases
// that interface. The board link retains its existing six-key report format.
template<size_t N>
constexpr KeyboardReport mergeKeyboardReports(const KeyboardReport (&reports)[N]) {
  KeyboardReport merged{};
  size_t count = 0;
  for (const auto &report : reports) {
    merged.modifiers |= report.modifiers;
    for (uint8_t code : report.codes) {
      if (code < 4) continue;  // Empty entries and HID error usages are not keys.
      size_t position = 0;
      while (position < count && merged.codes[position] < code) ++position;
      if (position == 6 || (position < count && merged.codes[position] == code)) continue;
      for (size_t i = 5; i > position; --i) merged.codes[i] = merged.codes[i - 1];
      merged.codes[position] = code;
      if (count < 6) ++count;
    }
  }
  return merged;
}
}
