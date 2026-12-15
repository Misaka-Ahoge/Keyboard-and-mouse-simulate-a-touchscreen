#pragma once
#include <cstdint>
bool usbh_edpt_busy(uint8_t, uint8_t);
void usbh_defer_func(void (*)(void *), void *, bool);
