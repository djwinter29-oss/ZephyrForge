/**
 * @file usb_device.h
 * @brief USB HID management transport.
 */
#ifndef ZEPHYRFORGE_USB_DEVICE_H
#define ZEPHYRFORGE_USB_DEVICE_H

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_ZF_USB_HID)
/** Register the USB HID composite device. Returns 0 or a negative errno. */
int zf_usb_device_init(void);
/** True while the host has configured the USB device. */
bool zf_usb_device_configured(void);
/** Publish due Input reports; call from the main loop. */
void zf_usb_device_poll(void);
/**
 * Return the next publication or completion-diagnostic deadline, or INT64_MAX while USB is idle/stuck.
 * A stuck diagnostic does not release the report buffer.
 */
int64_t zf_usb_device_next_deadline(void);
/** True after an accepted Input report misses its completion deadline; cleared by completion or disconnect. */
bool zf_usb_device_submission_stuck(void);
/** Count Input report submissions rejected immediately by the HID driver. */
uint32_t zf_usb_device_submission_failures(void);
/** Detach from the host so it re-enumerates the device; returns 0 or a negative errno. */
int zf_usb_device_disable(void);
/** Reattach to the host after zf_usb_device_disable(); returns 0 or a negative errno. */
int zf_usb_device_enable(void);
#else
static inline int zf_usb_device_init(void)
{
	return 0;
}

static inline bool zf_usb_device_configured(void)
{
	return false;
}

static inline void zf_usb_device_poll(void)
{
}

static inline int64_t zf_usb_device_next_deadline(void)
{
	return INT64_MAX;
}

static inline bool zf_usb_device_submission_stuck(void)
{
	return false;
}

static inline uint32_t zf_usb_device_submission_failures(void)
{
	return 0;
}

#endif

#endif
