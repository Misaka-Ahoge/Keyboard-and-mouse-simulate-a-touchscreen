#pragma once
#include "KeyboardState.h"

namespace pm {
enum class KeyboardDecode { Accepted, Ignored, Rejected };

// The existing keyboard driver supports the boot 6-key layout. Confirm that
// exact layout from the descriptor instead of guessing offsets from bytes.
// If NKRO/custom keyboard layouts are added, extend this map and its tests
// before accepting them; do not reinterpret them as boot reports.
class KeyboardReportMap {
  struct Layout {
    uint8_t id = 0;
    uint16_t bits = 0;
    bool modifiers = false, reserved = false, keys = false;
  } layouts[8] = {};
  uint8_t count = 0;
  bool numbered = false;

  Layout *layout(uint8_t id) {
    for (uint8_t i = 0; i < count; ++i) if (layouts[i].id == id) return &layouts[i];
    if (count == 8) return nullptr;
    layouts[count].id = id;
    return &layouts[count++];
  }
  static bool supported(const Layout &report) {
    return report.bits == 64 && report.modifiers && report.reserved && report.keys;
  }
public:
  bool parse(const uint8_t *data, size_t length) {
    *this = {};
    if (!data || !length) return false;
    struct Globals { uint16_t page = 0, bits = 0, fields = 0; uint8_t id = 0; } global, stack[4];
    uint8_t stackSize = 0, depth = 0, keyboardDepth = 0;
    uint32_t usage = 0, usageMin = 0, usageMax = 0;
    for (size_t offset = 0; offset < length;) {
      const uint8_t prefix = data[offset++];
      if (prefix == 0xfe) return false;
      const uint8_t size = (prefix & 3) == 3 ? 4 : prefix & 3;
      if (offset + size > length) return false;
      uint32_t value = 0;
      for (uint8_t i = 0; i < size; ++i) value |= uint32_t(data[offset++]) << (8 * i);
      switch (prefix & 0xfc) {
        case 0x04: if (value > 0xffff) return false; global.page = uint16_t(value); break;
        case 0x74: if (value > 4096) return false; global.bits = uint16_t(value); break;
        case 0x94: if (value > 4096) return false; global.fields = uint16_t(value); break;
        case 0x84: if (!value || value > 255) return false; global.id = uint8_t(value); numbered = true; break;
        case 0xa4: if (stackSize == 4) return false; stack[stackSize++] = global; break;
        case 0xb4: if (!stackSize) return false; global = stack[--stackSize]; break;
        case 0x08: usage = size == 4 ? value : (uint32_t(global.page) << 16) | value; break;
        case 0x18: usageMin = size == 4 ? value : (uint32_t(global.page) << 16) | value; break;
        case 0x28: usageMax = size == 4 ? value : (uint32_t(global.page) << 16) | value; break;
        case 0xa0:
          if (depth == 255) return false;
          ++depth;
          if (!keyboardDepth && value == 1 && usage == 0x10006) keyboardDepth = depth;
          break;
        case 0xc0:
          if (!depth) return false;
          if (depth == keyboardDepth) keyboardDepth = 0;
          --depth;
          break;
        case 0x80: {
          Layout *report = layout(global.id);
          const uint32_t bits = uint32_t(global.bits) * global.fields;
          if (!report || uint32_t(report->bits) + bits > 4096) return false;
          if (keyboardDepth) {
            if (report->bits == 0 && global.bits == 1 && global.fields == 8 &&
                value == 2 && usageMin == 0x700e0 && usageMax == 0x700e7) report->modifiers = true;
            if (report->bits == 8 && bits == 8 && (value & 1)) report->reserved = true;
            if (report->bits == 16 && global.bits == 8 && global.fields == 6 &&
                value == 0 && global.page == 7) report->keys = true;
          }
          report->bits += uint16_t(bits);
          break;
        }
      }
      if ((prefix & 0x0c) == 0) usage = usageMin = usageMax = 0;
    }
    if (depth || stackSize) return false;
    bool found = false;
    for (uint8_t i = 0; i < count; ++i) {
      if (numbered && !layouts[i].id) return false;
      found |= supported(layouts[i]);
    }
    return found;
  }

  KeyboardDecode decode(const uint8_t *data, size_t length, KeyboardReport &out) const {
    if (!data || !length) return KeyboardDecode::Rejected;
    const uint8_t id = numbered ? *data++ : 0;
    if (numbered) --length;
    for (uint8_t i = 0; i < count; ++i) {
      const Layout &report = layouts[i];
      if (report.id != id) continue;
      if (!supported(report)) return KeyboardDecode::Ignored;
      return decodeBootKeyboard(data, length, out) ? KeyboardDecode::Accepted : KeyboardDecode::Rejected;
    }
    return KeyboardDecode::Rejected;
  }
};
}
