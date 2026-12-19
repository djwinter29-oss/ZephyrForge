#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_ZF_WIFI)
#include "wifi/wifi_station_internal.h"
#include "wifi/wifi_scan_table.h"
#include "app/runtime.h"
#include "platform/settings.h"

#include <errno.h>
#include <string.h>
#include <zephyr/net/net_if.h>

bool zf_wifi_test_active(void)
{
	bool active;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	active = test_state == ZF_WIFI_TESTING;
	k_mutex_unlock(&wifi_lock);
	return active;
}

bool zf_wifi_test_joined(void)
{
	bool joined;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	joined = test_state == ZF_WIFI_TEST_JOINED;
	k_mutex_unlock(&wifi_lock);
	return joined;
}

bool zf_wifi_scan_active(void)
{
	bool active;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	active = zf_wifi_station_scan_driver_busy();
	k_mutex_unlock(&wifi_lock);
	return active;
}

int zf_wifi_test_start(void)
{
	zf_wifi_network_t network = {0};
	int err;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (zf_wifi_station_radio_busy()) {
		err = -EBUSY;
		goto out;
	}
	err = zf_wifi_station_read_network(&network);
	if (err) {
		if (err == -EBUSY) {
			err = -EAGAIN;
		}
		goto out;
	}
	if (++test_generation == 0) {
		++test_generation;
	}
	test = network;
	if (iface == NULL) {
		test_state = ZF_WIFI_TEST_FAILED;
		join_detail = ZF_WIRELESS_DETAIL_RADIO;
		memset(test.password, 0, sizeof(test.password));
		err = -ENODEV;
		goto out;
	}
	if (owner == ZF_WIFI_OWNER_TEST) {
		zf_wifi_station_release_link();
	}
	test_state = ZF_WIFI_TESTING;
	join_detail = ZF_WIRELESS_DETAIL_NONE;
	retry_at = INT64_MAX;
out:
	k_mutex_unlock(&wifi_lock);
	for (volatile char *byte = network.password; byte < network.password + sizeof(network.password); ++byte) {
		*byte = 0;
	}
	if (!err) {
		zf_app_wakeup();
	}
	return err;
}

void zf_wifi_test_cancel(void)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	test_state = ZF_WIFI_OFF;
	memset(&test, 0, sizeof(test));
	if (owner != ZF_WIFI_OWNER_SAVED) {
		zf_wifi_station_release_link();
		zf_wifi_station_resume_saved_network(k_uptime_get());
	}
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
}

int zf_wifi_scan_start(void)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (iface == NULL) {
		k_mutex_unlock(&wifi_lock);
		return -ENODEV;
	}
	if (zf_wifi_station_radio_busy()) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (++scan_policy.generation == 0) {
		++scan_policy.generation;
	}
	scan_policy.phase = SCAN_QUEUED;
	scan_policy.deadline_ms = k_uptime_get() + ZF_WIFI_SCAN_TIMEOUT_MS;
	scan_policy.invalid_result = false;
	zf_wifi_scan_table_reset();
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
	return 0;
}

int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length, int8_t *rssi,
		       uint8_t *security)
{
	zf_wifi_scan_entry_t entry;
	int err;

	if (ssid == NULL || ssid_length == NULL || rssi == NULL || security == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (zf_wifi_station_scan_driver_busy()) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (scan_policy.phase != SCAN_COMPLETE || generation != scan_policy.generation) {
		k_mutex_unlock(&wifi_lock);
		return -ESTALE;
	}
	err = zf_wifi_scan_table_get(index, &entry);
	if (err != 0) {
		k_mutex_unlock(&wifi_lock);
		return err;
	}
	memcpy(ssid, entry.ssid, sizeof(entry.ssid));
	*ssid_length = entry.ssid_length;
	*rssi = entry.rssi;
	*security = entry.security;
	k_mutex_unlock(&wifi_lock);
	return 0;
}

static void ipv4_address(uint8_t out[4])
{
	const struct in_addr *address = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);

	if (address != NULL) {
		memcpy(out, address->s4_addr, 4);
	}
}

int zf_wifi_status(zf_wireless_t *status, bool *configured)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err;
	bool saved_network;

	if (status == NULL || configured == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);

	if (err) {
		k_mutex_unlock(&wifi_lock);
		return err;
	}
	saved_network = ssid_length != 0;
	status->wifi_state = ZF_WIFI_OFF;
	memset(status->ipv4, 0, sizeof(status->ipv4));
	status->ssid_length = 0;
	memset(status->ssid, 0, sizeof(status->ssid));
	status->scan_state = ZF_SCAN_IDLE;
	status->scan_generation = scan_policy.generation;
	status->scan_count = 0;
	status->test_generation = test_generation;
	const uint8_t *shown_ssid = test.ssid_length ? test.ssid : ssid;
	uint8_t shown_length = test.ssid_length ? test.ssid_length : ssid_length;

	if (test_state != ZF_WIFI_OFF) {
		status->wifi_state = test_state;
		status->detail = test_state == ZF_WIFI_TEST_FAILED ? join_detail : ZF_WIRELESS_DETAIL_NONE;
	} else if (!saved_enabled) {
		status->wifi_state = ZF_WIFI_OFF;
	} else if (link == LINK_UP) {
		status->wifi_state = ZF_WIFI_CONNECTED;
	} else if (saved_failure >= 0) {
		status->wifi_state = ZF_WIFI_FAILED;
		if (saved_failure != ZF_WIRELESS_DETAIL_NONE) {
			status->detail = (uint8_t)saved_failure;
		}
	} else {
		status->wifi_state = ssid_length || link == LINK_CONNECTING ? ZF_WIFI_CONNECTING : ZF_WIFI_OFF;
	}
	if (link == LINK_UP && iface != NULL) {
		ipv4_address(status->ipv4);
	}
	status->ssid_length = shown_length;
	if (shown_length) {
		memcpy(status->ssid, shown_ssid, shown_length);
	}
	switch (scan_policy.phase) {
	case SCAN_IDLE:
		status->scan_state = ZF_SCAN_IDLE;
		break;
	case SCAN_QUEUED:
	case SCAN_ACTIVE:
		status->scan_state = ZF_SCAN_RUNNING;
		break;
	case SCAN_COMPLETE:
		status->scan_state = ZF_SCAN_COMPLETE;
		break;
	case SCAN_QUARANTINED:
	case SCAN_FAILED:
		status->scan_state = ZF_SCAN_FAILED;
		break;
	}
	status->scan_generation = scan_policy.generation;
	status->scan_count = scan_policy.phase == SCAN_COMPLETE ? zf_wifi_scan_table_count() : 0;
	*configured = saved_network;

	k_mutex_unlock(&wifi_lock);
	return 0;
}
#endif
