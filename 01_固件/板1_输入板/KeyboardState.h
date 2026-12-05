#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pm {
struct KeyboardReport {
  uint8_t modifiers = 0;
  uint8_t codes[6] = {};
};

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
