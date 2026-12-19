#pragma once
enum { HCD_EVENT_XFER_COMPLETE, USBH_EVENT_FUNC_CALL, HCD_EVENT_DEVICE_ATTACH, HCD_EVENT_DEVICE_REMOVE };
enum { HID_ITF_PROTOCOL_KEYBOARD = 1, HID_ITF_PROTOCOL_MOUSE = 2 };
struct tuh_bus_info_t { uint8_t hub_addr; };
struct tuh_itf_info_t { tusb_desc_interface_t desc; };
inline bool tuh_bus_info_get(uint8_t, tuh_bus_info_t *bus) { bus->hub_addr = 8; return true; }
inline unsigned tuh_hid_itf_get_count(uint8_t) { return 2; }
inline bool tuh_hid_mounted(uint8_t addr, unsigned index) {
  return (addr == 1 && index == 1) || (addr == 2 && (index == 3 || index == 4));
}
inline bool tuh_hid_itf_get_info(uint8_t, unsigned, tuh_itf_info_t *) { return true; }
inline uint8_t tuh_hid_interface_protocol(uint8_t, unsigned index) { return index == 3 ? 2 : 1; }
inline bool tuh_hid_receive_ready(uint8_t, unsigned) { return false; }
