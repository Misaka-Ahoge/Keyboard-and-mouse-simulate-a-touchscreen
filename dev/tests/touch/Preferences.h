#pragma once
struct Preferences {
  static inline uint32_t stored = 0;
  static inline bool writable = true;
  bool begin(const char*, bool) { return true; }
  uint32_t getUInt(const char*, uint32_t fallback) { return stored ? stored : fallback; }
  size_t putUInt(const char*, uint32_t pair) {
    if (!writable) return 0;
    stored = pair;
    return sizeof(pair);
  }
  void end() {}
};
