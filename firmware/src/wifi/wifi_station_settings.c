/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi.h"
#include "wifi/wifi_station_internal.h"
#include "wifi/wifi_station_settings.h"

#include <errno.h>
#include <string.h>

#include "settings/settings.h"

K_MUTEX_DEFINE(wifi_lock);
bool retry_blocked;
static uint16_t settings_generation;

int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length, bool *changed)
{
	int err;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_wifi_station_settings_set_ssid(ssid, length, changed);
	if (!err) {
		retry_blocked |= *changed;
	}
	k_mutex_unlock(&wifi_lock);
	return err;
}

int zf_wifi_set_password(const uint8_t *password, uint8_t length)
{
	int err;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_wifi_station_settings_set_password(password, length);
	if (!err) {
		retry_blocked = true;
	}
	k_mutex_unlock(&wifi_lock);
	return err;
}

uint16_t zf_wifi_settings_begin(void)
{
	uint16_t generation;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (++settings_generation == 0) {
		++settings_generation;
	}
	generation = settings_generation;
	k_mutex_unlock(&wifi_lock);
	return generation;
}

void zf_wifi_settings_complete(uint16_t generation, int result)
{
	if (result == -EBUSY) {
		return;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (generation == settings_generation) {
		retry_blocked = result != 0;
	}
	k_mutex_unlock(&wifi_lock);
}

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
