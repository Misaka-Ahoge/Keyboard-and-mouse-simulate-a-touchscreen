#pragma once
#include "USBHostHIDKeyboard.h"
#include <algorithm>
using std::min;
struct MouseSerialMock { template<class... T> void printf(const char *, T...) {} void println() {} };
inline MouseSerialMock Serial;
using USBHostHIDMouseReportCb = void (*)(int16_t, int16_t, uint8_t, int8_t, void *);
class USBHostHIDMouse : public USBHostHIDKeyboard {};
