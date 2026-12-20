/* SPDX-License-Identifier: BSD-3-Clause */
#include "app/runtime.h"
#include "protocol/report_codec.h"
#include "settings/settings.h"
#include "bluetooth/ble_gatt.h"
#include "wifi/wifi.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

K_MUTEX_DEFINE(app_mutex);
static struct net_if *wifi_iface;
static struct wifi_iface_status station_status;
static unsigned int connect_requests;
static int connect_error;
static unsigned int scan_requests;
static unsigned int disconnect_requests;
static char settings_ssid[ZF_SSID_MAX_BYTES + 1] = "saved";
static char settings_password[ZF_WIFI_PASSWORD_SIZE] = "old-password";
static bool settings_busy;

#include "../wifi/scan_device.h"

void zf_app_lock(void) { zassert_ok(k_mutex_lock(&app_mutex, K_FOREVER)); }
void zf_app_unlock(void) { zassert_ok(k_mutex_unlock(&app_mutex)); }
void zf_app_wakeup(void) {}
int zf_settings_read_wifi(uint8_t *ssid, uint8_t *ssid_length, char *password, uint8_t *password_length)
{
	if (settings_busy) {
		return -EBUSY;
	}
	if (ssid) {
		memset(ssid, 0, ZF_SSID_MAX_BYTES);
		memcpy(ssid, settings_ssid, strlen(settings_ssid));
	}
	if (ssid_length) {
		*ssid_length = (uint8_t)strlen(settings_ssid);
	}
	if (password_length) {
		*password_length = (uint8_t)strlen(settings_password);
	}
	if (password) {
		memset(password, 0, ZF_WIFI_PASSWORD_SIZE);
		memcpy(password, settings_password, strlen(settings_password));
	}
	return 0;
}

int zf_settings_write_wifi(const uint8_t *ssid, uint8_t ssid_length,
			   const uint8_t *password, uint8_t password_length)
{
	if (ssid_length > ZF_SSID_MAX_BYTES || (!ssid && ssid_length) ||
	    (password_length && (!password || password_length < 8 || password_length > ZF_WIFI_PASSWORD_MAX ||
				 memchr(password, 0, password_length) != NULL || !ssid_length))) {
		return -EINVAL;
	}
	if (settings_busy) {
		return -EBUSY;
	}
	memset(settings_ssid, 0, sizeof(settings_ssid));
	if (ssid_length) {
		memcpy(settings_ssid, ssid, ssid_length);
	}
	memset(settings_password, 0, sizeof(settings_password));
	if (password_length) {
		memcpy(settings_password, password, password_length);
	}
	return 0;
}

int zf_settings_clear_wifi(void) { return zf_settings_write_wifi(NULL, 0, NULL, 0); }

static zf_wireless_t scan_snapshot(void)
{
	zf_wireless_t status = {0};
	bool configured;

	zf_app_lock();
	(void)zf_wifi_status(&status, &configured);
	zf_app_unlock();
	return status;
}

struct net_if *zf_test_wifi_iface(void) { return wifi_iface; }

int net_mgmt_NET_REQUEST_WIFI_CONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(struct wifi_connect_req_params));
	zassert_not_null(data);
	const struct wifi_connect_req_params *params = data;

	zf_app_lock();
	zassert_equal(params->ssid_length, strlen(settings_ssid));
	zassert_mem_equal(params->ssid, settings_ssid, params->ssid_length);
	zassert_equal(params->psk_length, strlen(settings_password));
	zassert_mem_equal(params->psk, settings_password, params->psk_length);
	zf_app_unlock();
	++connect_requests;
	station_status.state = WIFI_STATE_ASSOCIATING;
	return connect_error;
}

static int start_radio_scan(void)
{
	++scan_requests;
	return 0;
}

int net_mgmt_NET_REQUEST_WIFI_IFACE_STATUS(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(station_status));
	zassert_not_null(data);
	memcpy(data, &station_status, sizeof(station_status));
	return 0;
}

int net_mgmt_NET_REQUEST_WIFI_DISCONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	struct wifi_status status = {.status = 0};

	ARG_UNUSED(request);
	ARG_UNUSED(data);
	ARG_UNUSED(size);
	++disconnect_requests;
	station_status.state = WIFI_STATE_DISCONNECTED;
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &status, sizeof(status));
	return 0;
}

static uint8_t wireless_state(void)
{
	zf_wireless_t status = {0};
	bool configured;

	zf_app_lock();
	(void)zf_wifi_status(&status, &configured);
	zf_app_unlock();
	return status.wifi_state;
}

static void *recovery_setup(void)
{
	wifi_iface = net_if_get_default();
	zassert_not_null(wifi_iface);
	k_sleep(K_MSEC(1));
	zf_wifi_init(true);
	return NULL;
}

static void recovery_before(void *fixture)
{
	ARG_UNUSED(fixture);
	settings_busy = false;
	connect_error = 0;
	zf_wifi_settings_complete(zf_wifi_settings_begin(), -EIO);
	if (zf_wifi_scan_active()) {
		report_scan(wifi_iface, 0, NULL);
	}
	station_status.state = WIFI_STATE_DISCONNECTED;
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, wifi_iface);
	for (int i = 0; i < 10; ++i) {
		k_sleep(K_MSEC(5));
		zf_wifi_poll();
	}
	zf_wifi_test_cancel();
	strcpy(settings_ssid, "saved");
	strcpy(settings_password, "old-password");
	connect_requests = disconnect_requests = scan_requests = 0;
	zf_wifi_settings_complete(zf_wifi_settings_begin(), 0);
}

static void start_saved_join(void)
{
	zf_wifi_poll();
	k_sleep(K_MSEC(20));
	zassert_equal(connect_requests, 1);
}

ZTEST(wifi_recovery, test_password_requires_ssid)
{
	bool changed;

	zassert_ok(zf_wifi_set_ssid(NULL, 0, &changed));
	zassert_true(changed);
	zassert_equal(-ENOENT, zf_wifi_set_password((const uint8_t *)"password", 8));
	zassert_equal(0, settings_password[0]);
}

ZTEST(wifi_recovery, test_stale_settings_completion_cannot_release_retry)
{
	uint16_t old = zf_wifi_settings_begin();
	uint16_t current = zf_wifi_settings_begin();

	zf_wifi_settings_complete(current, -EIO);
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX);
	zf_wifi_settings_complete(old, 0);
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "stale completion must not unblock retries");
	zf_wifi_settings_complete(current, 0);
	zassert_true(zf_wifi_next_deadline() <= k_uptime_get());
}

ZTEST(wifi_recovery, test_credential_edits_and_retry_contention)
{
	bool changed;

	zassert_ok(zf_wifi_set_ssid((const uint8_t *)"other", 5, &changed));
	zassert_true(changed);
	zassert_equal(0, settings_password[0], "a changed SSID must clear its previous password");
	zassert_ok(zf_wifi_set_ssid((const uint8_t *)"saved", 5, &changed));
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 0, "unsaved Wi-Fi edits must not reach the driver");
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "unsaved Wi-Fi edits must not arm automatic retries");
	zf_wifi_settings_complete(zf_wifi_settings_begin(), 0);
	zassert_ok(zf_wifi_set_password((const uint8_t *)"old-password", 12));
	zf_wifi_settings_complete(zf_wifi_settings_begin(), -EBUSY);
	for (int i = 0; i < 1200; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 0, "a rejected reload must not clear the password-edit guard");
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "a rejected reload must leave retries paused");
	zf_wifi_settings_complete(zf_wifi_settings_begin(), -EIO);
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "a failed reload must leave retries paused");
	zf_wifi_settings_complete(zf_wifi_settings_begin(), 0);
	zassert_true(zf_wifi_next_deadline() <= k_uptime_get(), "a successful reload must resume the saved join");
	zassert_ok(zf_wifi_set_ssid((const uint8_t *)"saved", 5, &changed));
	zassert_false(changed);
	zassert_equal(0, strcmp(settings_password, "old-password"), "an unchanged SSID must retain its password");
	zassert_equal(-EINVAL, zf_wifi_set_ssid(NULL, 5, &changed));
	zassert_equal(-EINVAL, zf_wifi_set_password((const uint8_t *)"short", 5));
	settings_busy = true;
	zassert_equal(-EBUSY, zf_wifi_set_ssid((const uint8_t *)"other", 5, &changed));
	zassert_equal(-EBUSY, zf_wifi_set_password((const uint8_t *)"new-password", 12));
	zassert_str_equal("saved", settings_ssid);
	zassert_str_equal("old-password", settings_password);
	zf_wifi_poll();
	int64_t retry_deadline = zf_wifi_next_deadline();

	zassert_true(retry_deadline > k_uptime_get() && retry_deadline != INT64_MAX);
	k_sleep(K_TIMEOUT_ABS_MS(retry_deadline + 1));
	zassert_equal(zf_wifi_next_deadline(), retry_deadline, "an overdue retry must remain actionable");
	zf_wifi_poll();
	retry_deadline = zf_wifi_next_deadline();
	zassert_true(retry_deadline > k_uptime_get() && retry_deadline != INT64_MAX,
		     "settings contention must reschedule the retry");
	zassert_equal(connect_requests, 0, "settings contention must defer the saved join");
	settings_busy = false;
	for (int i = 0; i < 1200 && connect_requests == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 1, "saved network should start before recovery");
}

ZTEST(wifi_recovery, test_saved_link_cleanup_and_cancel)
{
	start_saved_join();
	zf_app_lock();
	strcpy(settings_ssid, "new-network");
	strcpy(settings_password, "new-password");
	zf_app_unlock();
	zf_wireless_t snapshot = scan_snapshot();

	zassert_equal(snapshot.ssid_length, strlen(settings_ssid));
	zassert_mem_equal(snapshot.ssid, settings_ssid, snapshot.ssid_length);
	station_status.state = WIFI_STATE_ASSOCIATED;
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, wifi_iface);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zf_wireless_t before_cleanup = scan_snapshot();

	zassert_equal(zf_wifi_test_start(), -EBUSY, "automatic connection cleanup must exclude explicit joins");
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "automatic connection cleanup must exclude scans");
	zassert_equal(scan_snapshot().test_generation, before_cleanup.test_generation);
	zassert_equal(scan_snapshot().scan_generation, before_cleanup.scan_generation);
	for (int i = 0; i < 2300 && disconnect_requests == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnect_requests, 1, "interface loss must dispatch cleanup");
	for (int i = 0; i < 1200 && connect_requests == 1; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 2, "confirmed recovery must release the saved-network owner");

	struct in_addr address;

	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(net_addr_pton(AF_INET, "192.0.2.2", &address));
	zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, wifi_iface);
	for (int i = 0; i < 100 && wireless_state() != 2; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wireless_state(), 2, "saved connection should reach connected before link-loss test");

	unsigned int connects_before_cancel = connect_requests;
	unsigned int disconnects_before_cancel = disconnect_requests;

	zassert_ok(zf_wifi_test_start());
	zassert_true(zf_wifi_test_active());
	zf_wifi_test_cancel();
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wireless_state(), ZF_WIFI_CONNECTED, "canceling an undispatched test must keep the saved link");
	zassert_equal(connect_requests, connects_before_cancel);
	zassert_equal(disconnect_requests, disconnects_before_cancel);

	unsigned int disconnects_before_link_loss = disconnect_requests;

	zf_app_lock();
	settings_ssid[0] = '\0';
	settings_password[0] = '\0';
	zf_app_unlock();
	station_status.state = WIFI_STATE_ASSOCIATED;
	zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
	for (int i = 0; i < 17; ++i) {
		net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, wifi_iface);
	}
	k_sleep(K_MSEC(20));
	/* No interface-down event: the periodic check must still clear the driver's association. */
	for (int i = 0; i < 2300 && disconnect_requests == disconnects_before_link_loss; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnect_requests, disconnects_before_link_loss + 1,
		      "operational link loss must explicitly clear the AIROC driver's association");
	for (int i = 0; i < 1400 && wireless_state() != ZF_WIFI_OFF; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wireless_state(), ZF_WIFI_OFF);
	zassert_equal(connect_requests, 2, "an empty cached SSID must not reach the driver");
	zf_app_lock();
	strcpy(settings_ssid, "replacement");
	strcpy(settings_password, "replacement-password");
	zf_app_unlock();
	for (int i = 0; i < 1400 && connect_requests == 2; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 3, "saved network should reconnect after driver cleanup");
}

ZTEST(wifi_recovery, test_saved_join_timeout_and_retry)
{
	start_saved_join();
	int64_t connect_deadline = zf_wifi_next_deadline();

	zassert_true(connect_deadline > k_uptime_get() && connect_deadline != INT64_MAX);
	k_sleep(K_TIMEOUT_ABS_MS(connect_deadline + 1));
	zf_wifi_poll();
	zassert_equal(wireless_state(), ZF_WIFI_FAILED, "an elapsed join deadline must fail the saved attempt");
	zassert_equal(scan_snapshot().detail, ZF_WIRELESS_DETAIL_TIMEOUT);
	zassert_equal(zf_wifi_test_start(), -EBUSY, "a timed-out join must retain cleanup ownership");
	zassert_equal(zf_wifi_scan_start(), -EBUSY);
	zassert_true(zf_wifi_next_deadline() > k_uptime_get(), "cleanup must consume the expired join deadline");
	for (int i = 0; i < 2400 && connect_requests == 1; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 2, "confirmed cleanup must allow the paced saved retry");
	zassert_equal(wireless_state(), ZF_WIFI_CONNECTING);
	zassert_equal(scan_snapshot().detail, ZF_WIRELESS_DETAIL_NONE, "a retry must clear the old timeout");
}

ZTEST(wifi_recovery, test_failed_join_interface_down_ordering)
{
	struct wifi_status failed_connect = {.status = -EALREADY};
	struct wifi_status failed_disconnect = {.status = -1};

	connect_error = -EALREADY;
	start_saved_join();
	for (int order = 0; order < 3; ++order) {
		unsigned int leaves = disconnect_requests;
		unsigned int joins = connect_requests;

		if (order == 0) {
			station_status.state = WIFI_STATE_DISCONNECTED;
			net_mgmt_event_notify(NET_EVENT_IF_DOWN, wifi_iface);
		}
		net_mgmt_event_notify_with_info(NET_EVENT_WIFI_CONNECT_RESULT, wifi_iface, &failed_connect,
						sizeof(failed_connect));
		if (order == 2) {
			k_sleep(K_MSEC(20));
			zf_wifi_poll();
			zassert_equal(wireless_state(), ZF_WIFI_CONNECTING);
			zassert_equal(disconnect_requests, leaves);
		}
		if (order != 0) {
			station_status.state = WIFI_STATE_DISCONNECTED;
			net_mgmt_event_notify(NET_EVENT_IF_DOWN, wifi_iface);
		}
		k_sleep(K_MSEC(20));
		zf_wifi_poll();
		for (int i = 0; i < 100 && wireless_state() != ZF_WIFI_FAILED; ++i) {
			k_sleep(K_MSEC(5));
			zf_wifi_poll();
		}
		zassert_equal(disconnect_requests, leaves);
		zassert_equal(wireless_state(), ZF_WIFI_FAILED);
		k_sleep(K_MSEC(20));
		zf_wifi_poll();
		int64_t retry_deadline = zf_wifi_next_deadline();
		zassert_true(retry_deadline > k_uptime_get() && retry_deadline != INT64_MAX);
		net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, wifi_iface, &failed_disconnect,
						sizeof(failed_disconnect));
		k_sleep(K_MSEC(20));
		zf_wifi_poll();
		zassert_equal(zf_wifi_next_deadline(), retry_deadline, "late failure must not reopen cleanup");
		if (order == 2) {
			connect_error = 0;
		}
		k_sleep(K_TIMEOUT_ABS_MS(retry_deadline + 1));
		zf_wifi_poll();
		k_sleep(K_MSEC(20));
		zassert_equal(connect_requests, joins + 1);
	}
}

ZTEST(wifi_recovery, test_timed_out_scan_fences_automatic_saved_join)
{
	start_saved_join();
	unsigned int joins_before_scan = connect_requests;

	zf_app_lock();
	zassert_ok(zf_wifi_scan_start());
	zf_app_unlock();
	zf_wifi_poll();
	for (int i = 0; i < 100 && scan_requests == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(scan_requests, 1);

	for (int i = 0; i < 2200 && scan_snapshot().scan_state == ZF_SCAN_RUNNING; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_FAILED);
	zassert_true(zf_wifi_scan_active(), "the timed-out driver operation remains quarantined");
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, joins_before_scan, "automatic saved reconnect must wait for scan completion");
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "a quarantined scan must not spin on the saved retry");
}

ZTEST_SUITE(wifi_recovery, NULL, recovery_setup, recovery_before, NULL, NULL);
