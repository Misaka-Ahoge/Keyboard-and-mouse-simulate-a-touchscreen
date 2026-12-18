#pragma once
struct ProfileStore {
  bool begin() { return true; }
  size_t load(uint8_t*) { return 0; }
  esp_err_t save(const uint8_t*,size_t) { return ESP_OK; }
};
