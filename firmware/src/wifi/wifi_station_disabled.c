#include "wifi/wifi.h"
#include "wifi/wifi_station_internal.h"
#include "settings/settings.h"

#include <errno.h>
#include <string.h>

#if !IS_ENABLED(CONFIG_ZF_WIFI)
void zf_wifi_init(bool enabled)
{
	(void)enabled;
}

void zf_wifi_poll(void)
{
}

int64_t zf_wifi_next_deadline(void)
{
	return INT64_MAX;
}

bool zf_wifi_test_active(void)
{
	return false;
}

bool zf_wifi_test_joined(void)
{
	return false;
}

bool zf_wifi_scan_active(void)
{
	return false;
}

int zf_wifi_test_start(void)
{
	return -ENOTSUP;
}

void zf_wifi_test_cancel(void)
{
}

int zf_wifi_scan_start(void)
{
	return -ENOTSUP;
}

int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length,
		       int8_t *rssi, uint8_t *security)
{
	if (ssid == NULL || ssid_length == NULL || rssi == NULL || security == NULL) {
		return -EINVAL;
	}
	(void)generation;
	(void)index;
	(void)ssid;
	(void)ssid_length;
	(void)rssi;
	(void)security;
	return -ENOTSUP;
}

int zf_wifi_status(zf_wireless_t *status, bool *configured)
{
	int err;
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;

	if (status == NULL || configured == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);

	if (err == 0) {
		status->wifi_state = ZF_WIFI_OFF;
		memset(status->ipv4, 0, sizeof(status->ipv4));
		status->scan_state = ZF_SCAN_IDLE;
		status->scan_generation = 0;
		status->scan_count = 0;
		status->test_generation = 0;
		memset(status->ssid, 0, sizeof(status->ssid));
		status->ssid_length = ssid_length;
		memcpy(status->ssid, ssid, ssid_length);
		*configured = ssid_length != 0;
	}
	k_mutex_unlock(&wifi_lock);
	return err;
}
#endif
