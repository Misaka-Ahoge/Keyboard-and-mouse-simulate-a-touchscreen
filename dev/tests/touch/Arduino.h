#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <array>
#include <vector>
using std::min;
using std::max;
uint32_t tick = 100;
uint32_t millis() { return tick; }
void delay(uint32_t n) { tick += n; }
long random(long) { return 0; }
bool useUpperBound = false;
long random(long low, long high) { return useUpperBound ? high - 1 : low; }
float constrain(float v, float low, float high) { return std::clamp(v, low, high); }
enum { INPUT_PULLUP, OUTPUT, LOW, SERIAL_8N1, ESP_OK, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG };
using esp_err_t = int;
const char *esp_err_to_name(int) { return ""; }
void rgbLedWrite(int,int,int,int) {}
void pinMode(int,int) {}
void digitalWrite(int,int) {}
struct Stream {
  int available() { return 0; }
  int read() { return -1; }
  void write(const uint8_t*, size_t) {}
};
struct HardwareSerial : Stream {
  int space = 128;
  int availableForWrite() { return space; }
  std::vector<std::array<char,128>> lines;
  void setRxBufferSize(int) {}
  template<class... T> void begin(T...) {}
  template<class... T> void printf(const char *fmt,T... args) {
    lines.emplace_back();
    snprintf(lines.back().data(),128,fmt,args...);
  }
} Serial, Serial1;
