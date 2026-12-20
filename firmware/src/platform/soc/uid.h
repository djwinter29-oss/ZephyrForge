#ifndef ZEPHYRFORGE_SOC_UID_H
#define ZEPHYRFORGE_SOC_UID_H

#include <errno.h>
#include <zephyr/drivers/hwinfo.h>

/** A partial hardware ID must never become a valid serial number. */
static inline int zf_read_hardware_id(uint8_t *data, size_t size)
{
	ssize_t length = hwinfo_get_device_id(data, size);

	if (length < 0) {
		return (int)length;
	}
	return (size_t)length == size ? 0 : -EIO;
}

#endif
