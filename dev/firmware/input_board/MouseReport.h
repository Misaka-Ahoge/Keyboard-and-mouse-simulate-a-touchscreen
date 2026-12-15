#pragma once
#include <stddef.h>
#include <stdint.h>

namespace pm {
struct MouseField {
  uint16_t offset = 0;
  uint8_t bits = 0;
  bool negative = false;
};
struct MouseLayout {
  uint8_t id = 0;
  uint16_t inputBits = 0;
  MouseField buttons[5] = {}, x = {}, y = {}, wheel = {};
};
struct MouseReport {
  int16_t x = 0, y = 0;
  uint8_t buttons = 0;
  int8_t wheel = 0;
};

class MouseReportMap {
  MouseLayout layouts[8] = {};
  uint8_t count = 0;
  bool numbered = false;

  constexpr MouseLayout *layout(uint8_t id) {
    for (uint8_t i = 0; i < count; ++i) if (layouts[i].id == id) return &layouts[i];
    if (count == 8) return nullptr;
    layouts[count].id = id;
    return &layouts[count++];
  }
  static constexpr int32_t read(const uint8_t *data, MouseField field) {
    uint32_t value = 0;
    for (uint8_t bit = 0; bit < field.bits; ++bit) {
      const size_t position = field.offset + bit;
      value |= uint32_t((data[position / 8] >> (position % 8)) & 1) << bit;
    }
    if (field.negative && field.bits && (value & (uint32_t(1) << (field.bits - 1))))
      return int32_t(value) - int32_t(uint32_t(1) << field.bits);
    return int32_t(value);
  }
public:
  constexpr bool parse(const uint8_t *data, size_t length) {
    *this = {};
    struct Globals {
      uint16_t page = 0;
      uint8_t bits = 0, id = 0;
      uint16_t fields = 0;
      bool negative = false;
    } global, stack[4];
    uint8_t stackSize = 0, usageCount = 0, depth = 0, mouseDepth = 0;
    uint32_t usages[16] = {}, usageMin = 0;
    bool hasRange = false;
    for (size_t offset = 0; offset < length;) {
      const uint8_t prefix = data[offset++];
      if (prefix == 0xfe) return false;
      const uint8_t size = (prefix & 3) == 3 ? 4 : prefix & 3;
      if (offset + size > length) return false;
      uint32_t value = 0;
      for (uint8_t i = 0; i < size; ++i) value |= uint32_t(data[offset++]) << (8 * i);
      switch (prefix & 0xfc) {
        case 0x04: global.page = uint16_t(value); break;
        case 0x14: global.negative = size && (value & (uint32_t(1) << (size * 8 - 1))); break;
        case 0x74: if (value > 16) return false; global.bits = uint8_t(value); break;
        case 0x94: if (value > 512) return false; global.fields = uint16_t(value); break;
        case 0x84: if (!value || value > 255) return false; global.id = uint8_t(value); numbered = true; break;
        case 0xa4: if (stackSize == 4) return false; stack[stackSize++] = global; break;
        case 0xb4: if (!stackSize) return false; global = stack[--stackSize]; break;
        case 0x08: if (usageCount < 16) usages[usageCount++] = size == 4 ? value : (uint32_t(global.page) << 16) | value; break;
        case 0x18: usageMin = size == 4 ? value : (uint32_t(global.page) << 16) | value; hasRange = true; break;
        case 0xa0:
          ++depth;
          if (!mouseDepth && value == 1 && usageCount && usages[0] == 0x10002) mouseDepth = depth;
          break;
        case 0xc0:
          if (depth == mouseDepth) mouseDepth = 0;
          if (depth) --depth;
          break;
        case 0x80: {
          MouseLayout *report = layout(global.id);
          if (!report || uint32_t(report->inputBits) + uint32_t(global.bits) * global.fields > 4096) return false;
          if (mouseDepth && !(value & 1) && (value & 2)) {
            for (uint16_t i = 0; i < global.fields; ++i) {
              const uint32_t usage = hasRange ? usageMin + i : (i < usageCount ? usages[i] : 0);
              MouseField field{uint16_t(report->inputBits + i * global.bits), global.bits, global.negative};
              if ((usage >> 16) == 9 && (usage & 0xffff) >= 1 && (usage & 0xffff) <= 5)
                report->buttons[(usage & 0xffff) - 1] = field;
              if (value & 4) {
                if (usage == 0x10030) report->x = field;
                if (usage == 0x10031) report->y = field;
                if (usage == 0x10038) report->wheel = field;
              }
            }
          }
          report->inputBits += global.bits * global.fields;
          break;
        }
      }
      // HID local usages apply to exactly one Main item.
      if ((prefix & 0x0c) == 0) { usageCount = 0; hasRange = false; }
    }
    for (uint8_t i = 0; i < count; ++i) if (layouts[i].x.bits && layouts[i].y.bits) return true;
    return false;
  }

  constexpr bool decode(const uint8_t *data, size_t length, MouseReport &out) const {
    if (!length) return false;
    const uint8_t id = numbered ? *data++ : 0;
    if (numbered) --length;
    for (uint8_t i = 0; i < count; ++i) {
      const auto &report = layouts[i];
      if (report.id != id || !report.x.bits || !report.y.bits || length * 8 < report.inputBits) continue;
      out = {};
      for (uint8_t b = 0; b < 5; ++b) if (read(data, report.buttons[b])) out.buttons |= 1 << b;
      out.x = int16_t(read(data, report.x)); out.y = int16_t(read(data, report.y));
      out.wheel = int8_t(read(data, report.wheel));
      return true;
    }
    return false;
  }
};
}
