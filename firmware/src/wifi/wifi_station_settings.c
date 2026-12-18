/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi.h"
#include "wifi/wifi_station_settings.h"

#include <errno.h>
#include <string.h>

#include "platform/settings.h"

int zf_wifi_station_settings_set_ssid(const uint8_t *ssid, uint8_t length, bool *changed)
{
	uint8_t current[ZF_SSID_MAX_BYTES];
	uint8_t current_length;
	int err;

	if (!changed || length > ZF_SSID_MAX_BYTES || (!ssid && length)) {
		return -EINVAL;
	}
	err = zf_settings_read_wifi(current, &current_length, NULL, NULL);
	if (!err) {
		bool different = length != current_length || (length && memcmp(ssid, current, length) != 0);

		if (different) {
			err = zf_settings_write_wifi(ssid, length, NULL, 0);
		}
		if (!err) {
			*changed = different;
		}
	}
	return err;
}

int zf_wifi_station_settings_set_password(const uint8_t *password, uint8_t length)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err;

	err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);
	if (!err && length && !ssid_length) {
		err = -ENOENT;
	} else if (!err) {
		err = zf_settings_write_wifi(ssid, ssid_length, password, length);
	}
	return err;
}
