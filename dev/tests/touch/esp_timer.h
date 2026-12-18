#pragma once
uint64_t esp_timer_get_time() { return uint64_t(millis()) * 1000; }
