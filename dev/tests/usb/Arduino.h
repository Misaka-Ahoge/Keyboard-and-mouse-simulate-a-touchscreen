#pragma once
#include <cstdint>
#include <cstddef>
#define CFG_TUH_HUB 2
#define CFG_TUH_HID 21
#define CFG_TUH_DEVICE_MAX 7
#define __ATOMIC_RELEASE 0
#define __ATOMIC_ACQ_REL 0
template <typename T> inline void __atomic_store_n(T *p, T v, int) { *p = v; }
template <typename T> inline T __atomic_exchange_n(T *p, T v, int) { T old = *p; *p = v; return old; }
struct SerialMock { template <typename... T> void printf(const char *, T...) {} void println(const char *) {} };
inline SerialMock Serial;
enum { TUSB_DESC_INTERFACE = 4, TUSB_DESC_ENDPOINT = 5, TUSB_CLASS_HUB = 9, TUSB_CLASS_HID = 3, TUSB_XFER_INTERRUPT = 3 };
#pragma pack(push, 1)
struct tusb_desc_configuration_t { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; uint8_t bNumInterfaces, bConfigurationValue, iConfiguration, bmAttributes, bMaxPower; };
struct tusb_desc_interface_t { uint8_t bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints, bInterfaceClass, bInterfaceSubClass, bInterfaceProtocol, iInterface; };
struct tusb_desc_endpoint_t { uint8_t bLength, bDescriptorType, bEndpointAddress; struct { uint8_t xfer : 2; uint8_t rest : 6; } bmAttributes; uint16_t wMaxPacketSize; uint8_t bInterval; };
#pragma pack(pop)
inline uint16_t tu_le16toh(uint16_t n) { return n; }
bool tuh_mounted(uint8_t);
uint32_t millis();
