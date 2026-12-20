#ifndef ZEPHYRFORGE_USB_INTERNAL_H
#define ZEPHYRFORGE_USB_INTERNAL_H

#include <zephyr/device.h>

/** Register the production HID class with the supplied device. */
int zf_usb_hid_register(const struct device *hid);

#endif
