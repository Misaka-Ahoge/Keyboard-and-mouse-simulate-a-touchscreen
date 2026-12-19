#pragma once
// Match the ESP timer's monotonic microseconds across 32-bit millis() wrap.
uint32_t subTickUs = 0;
uint64_t esp_timer_get_time() {
  static uint32_t previous = 0;
  static uint64_t epoch = 0;
  const uint32_t now = millis();
  if (now < previous) epoch += 1ull << 32;
  previous = now;
  return (epoch + now) * 1000 + subTickUs;
}
