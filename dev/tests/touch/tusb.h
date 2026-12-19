#pragma once
bool mounted = true;
bool tud_mounted() { return mounted; }
std::vector<std::array<uint8_t,48>> reports;
std::vector<uint32_t> reportTimes;
bool tud_hid_n_report(int, int, const uint8_t *data, size_t n) {
  assert(n == 48 && mounted && ready);
  reports.emplace_back();
  reportTimes.push_back(millis());
  memcpy(reports.back().data(), data, n);
  return true;
}
