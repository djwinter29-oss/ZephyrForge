/* SPDX-License-Identifier: BSD-3-Clause */
#include "app/runtime.h"
#include "protocol/report_codec.h"
#include "platform/settings.h"
#include "bluetooth/ble_gatt.h"
#include "wifi/wifi.h"
#include "wifi/wifi_station_internal.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

K_MUTEX_DEFINE(app_mutex);
K_SEM_DEFINE(entered, 0, 1);
K_SEM_DEFINE(release_request, 0, 1);
K_SEM_DEFINE(finished, 0, 1);
K_SEM_DEFINE(service_wakeup, 0, 1);
static int connect_error;
static unsigned int disconnected;
static unsigned int status_queries;
static bool disconnect_uncertain;
static const char *settings_ssid = "";
static const char *settings_password = "";
static bool settings_busy;
static const char *expected_ssid;
static const char *expected_password;
static struct wifi_iface_status station_status;
static const struct in_addr station_ipv4 = {.s4_addr = {198, 51, 100, 1}};

#include "scan_device.h"

void zf_app_lock(void) { zassert_ok(k_mutex_lock(&app_mutex, K_FOREVER)); }
void zf_app_unlock(void) { zassert_ok(k_mutex_unlock(&app_mutex)); }
void zf_app_wakeup(void) { k_sem_give(&service_wakeup); }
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
		*ssid_length = strlen(settings_ssid);
	}
	if (password_length) {
		*password_length = strlen(settings_password);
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
	ARG_UNUSED(ssid);
	ARG_UNUSED(ssid_length);
	ARG_UNUSED(password);
	ARG_UNUSED(password_length);
	zassert_unreachable("unexpected Wi-Fi edit");
	return -EINVAL;
}

int zf_settings_clear_wifi(void) { return zf_settings_write_wifi(NULL, 0, NULL, 0); }

struct net_if *zf_test_wifi_iface(void) { return net_if_get_default(); }

static int blocked_request(void)
{
	k_sem_give(&entered);
	zassert_ok(k_sem_take(&release_request, K_SECONDS(20)));
	k_sem_give(&finished);
	return connect_error;
}

int net_mgmt_NET_REQUEST_WIFI_CONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(struct wifi_connect_req_params));
	zassert_not_null(data);
	const struct wifi_connect_req_params *params = data;

	zassert_equal(params->ssid_length, strlen(expected_ssid));
	zassert_mem_equal(params->ssid, expected_ssid, params->ssid_length);
	zassert_equal(params->psk_length, strlen(expected_password));
	if (params->psk_length) {
		zassert_mem_equal(params->psk, expected_password, params->psk_length);
	}
	station_status.state = WIFI_STATE_ASSOCIATING;
	return blocked_request();
}

int net_mgmt_NET_REQUEST_WIFI_IFACE_STATUS(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(station_status));
	zassert_not_null(data);
	++status_queries;
	memcpy(data, &station_status, sizeof(station_status));
	return 0;
}

static int start_radio_scan(void)
{
	return blocked_request();
}

int net_mgmt_NET_REQUEST_WIFI_DISCONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	struct wifi_status status = {.status = 0};

	ARG_UNUSED(request);
	ARG_UNUSED(data);
	ARG_UNUSED(size);
	++disconnected;
	if (disconnect_uncertain) {
		return -EIO;
	}
	station_status.state = WIFI_STATE_DISCONNECTED;
	station_status.ssid_len = 0;
	net_if_ipv4_addr_rm(iface, &station_ipv4);
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &status, sizeof(status));
	return 0;
}

static uint8_t wifi_state(void)
{
	zf_wireless_t status = {0};
	bool configured;

	zf_app_lock();
	(void)zf_wifi_status(&status, &configured);
	zf_app_unlock();
	return status.wifi_state;
}

static zf_wireless_t scan_snapshot(void)
{
	zf_wireless_t status = {0};
	bool configured;

	zf_app_lock();
	(void)zf_wifi_status(&status, &configured);
	zf_app_unlock();
	return status;
}

static void poll_for(uint8_t state)
{
	for (int i = 0; i < 100; ++i) {
		zf_wifi_poll();
		if (wifi_state() == state) {
			return;
		}
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wifi_state(), state);
}

static void poll_scan_for(uint8_t state)
{
	for (int i = 0; i < 100; ++i) {
		zf_wifi_poll();
		if (scan_snapshot().scan_state == state) {
			return;
		}
		k_sleep(K_MSEC(5));
	}
	zassert_equal(scan_snapshot().scan_state, state);
}

static void start_test(void)
{
	int64_t before;
	uint16_t scan_generation = scan_snapshot().scan_generation;

	settings_ssid = expected_ssid = "candidate";
	settings_password = expected_password = "password";
	zf_app_lock();
	zassert_ok(zf_wifi_test_start());
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "a queued join must exclude scans without management checks");
	zf_app_unlock();
	before = k_uptime_get();
	zf_wifi_poll();
	zassert_true(k_uptime_get() - before < 100, "join blocked the management loop");
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "an executing join must exclude scans");
	zassert_equal(scan_snapshot().scan_generation, scan_generation, "rejected scans must preserve their generation");
	zassert_true(zf_wifi_next_deadline() > k_uptime_get() && zf_wifi_next_deadline() != INT64_MAX,
		     "a blocking join must retain its timeout");
	zassert_ok(k_mutex_lock(&app_mutex, K_NO_WAIT), "join retained the application lock");
	k_mutex_unlock(&app_mutex);
}

static void finish_request(void)
{
	k_sem_give(&release_request);
	zassert_ok(k_sem_take(&finished, K_SECONDS(1)));
	k_sleep(K_MSEC(20));
}

static void set_station(const char *ssid, int state)
{
	memset(&station_status, 0, sizeof(station_status));
	station_status.state = state;
	station_status.ssid_len = strlen(ssid);
	memcpy(station_status.ssid, ssid, station_status.ssid_len);
	zassert_not_null(net_if_ipv4_addr_add(net_if_get_default(), &station_ipv4, NET_ADDR_MANUAL, 0));
}

static void *worker_setup(void)
{
	zassert_not_null(net_if_get_default());
	zf_wifi_init(false);
	return NULL;
}

static void worker_before(void *fixture)
{
	ARG_UNUSED(fixture);
	connect_error = 0;
	disconnect_uncertain = false;
	disconnected = 0;
	status_queries = 0;
	settings_busy = false;
	zf_wifi_settings_complete(zf_wifi_settings_begin(), -EIO);
}

ZTEST(wifi_worker, test_rejected_joins_preserve_driver_error)
{
	const int connect_errors[] = {-ETIMEDOUT, -EIO};
	struct net_if *iface = net_if_get_default();

	for (size_t error = 0; error < ARRAY_SIZE(connect_errors); ++error) {
		connect_error = connect_errors[error];
		start_test();
		for (int i = 0; i < 17; ++i) {
			net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
		}
		k_sleep(K_MSEC(20));
		station_status.state = WIFI_STATE_DISCONNECTED;
		finish_request();
		zassert_equal(wifi_state(), ZF_WIFI_TESTING, "worker must not publish a failure before polling");
		poll_for(ZF_WIFI_TEST_FAILED);
		zassert_equal(scan_snapshot().detail,
			      connect_error == -ETIMEDOUT ? ZF_WIRELESS_DETAIL_TIMEOUT : ZF_WIRELESS_DETAIL_NONE,
			      "a non-timeout driver error must not be reported as a timeout");
		zf_wifi_test_cancel();
	}
}

ZTEST(wifi_worker, test_scan_generation_and_worker_handoff)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_status success = {.status = 0};
	struct wifi_scan_result scan_result = {.ssid = "partial", .ssid_length = 7, .rssi = -30};

	connect_error = -EIO;
	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	for (int i = 0; i < 17; ++i) {
		net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	}
	report_scan(iface, success.status, NULL);
	k_sleep(K_MSEC(20));
	finish_request();
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_RUNNING, "worker must not publish scan failure");
	poll_scan_for(ZF_SCAN_FAILED);
	zassert_false(zf_wifi_scan_active(), "a rejected scan must release driver ownership");

	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	zassert_ok(zf_wifi_scan_start());
	report_scan(iface, 0, &scan_result);
	k_sleep(K_MSEC(20));
	k_sem_reset(&service_wakeup);
	k_sem_give(&release_request);
	zassert_ok(k_sem_take(&finished, K_SECONDS(1)));
	zassert_ok(k_sem_take(&service_wakeup, K_SECONDS(1)), "request completion must wake the service loop");
	zf_wifi_poll();
	zassert_true(zf_wifi_next_deadline() > k_uptime_get(), "queued scan must not spin while worker drains");
	zassert_ok(k_sem_take(&service_wakeup, K_SECONDS(1)), "the idle worker must wake the queued follow-up");
	connect_error = 0;
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)), "old scan request must not fail the new scan");
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_RUNNING);
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	zassert_equal(scan_snapshot().scan_count, 0, "a late result cannot enter an undispatched scan");
	finish_request();
}

ZTEST(wifi_worker, test_queued_scan_timeout_does_not_quarantine)
{
	struct wifi_status success = {.status = 0};

	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(net_if_get_default(), success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	zassert_ok(zf_wifi_scan_start());
	int64_t deadline = zf_wifi_next_deadline();

	zassert_true(deadline > k_uptime_get() && deadline != INT64_MAX);
	k_sleep(K_TIMEOUT_ABS_MS(deadline + 1));
	zf_wifi_poll();
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_FAILED);
	zassert_false(zf_wifi_scan_active(), "an undispatched scan owns no driver resources");
	finish_request();
	zf_wifi_poll();
}

ZTEST(wifi_worker, test_scan_results_and_quarantine)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_status success = {.status = 0};
	struct wifi_scan_result scan_result = {.ssid = "partial", .ssid_length = 7, .rssi = -30};
	struct wifi_scan_result weak_result = {.ssid = "weak", .ssid_length = 4, .rssi = -70};
	uint8_t entry_ssid[ZF_SSID_MAX_BYTES];
	uint8_t entry_length;
	int8_t entry_rssi;
	uint8_t entry_security;
	uint16_t scan_generation;
	int64_t before;

	zf_app_lock();
	zassert_ok(zf_wifi_scan_start());
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_RUNNING, "an admitted scan must report running before dispatch");
	zassert_equal(-EBUSY, zf_wifi_scan_start(), "reject a duplicate scan before driver dispatch");
	zassert_equal(-EBUSY, zf_wifi_test_start(),
		      "a candidate join must not overtake a pending scan");
	zf_app_unlock();
	scan_generation = scan_snapshot().scan_generation;
	zassert_equal(-EBUSY, zf_wifi_scan_entry(scan_generation, 0, entry_ssid, &entry_length, &entry_rssi,
						 &entry_security));
	before = k_uptime_get();
	zf_wifi_poll();
	zassert_true(k_uptime_get() - before < 100, "scan blocked the management loop");
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	zassert_ok(k_mutex_lock(&app_mutex, K_NO_WAIT), "driver retained the application lock");
	k_mutex_unlock(&app_mutex);
	for (int i = 0; i < 17; ++i) {
		net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	}
	k_sleep(K_MSEC(20));
	report_scan(iface, 0, &weak_result);
	report_scan(iface, 0, &scan_result);
	report_scan(iface, success.status, NULL);
	for (int i = 0; i < 100 && scan_snapshot().scan_state != ZF_SCAN_COMPLETE; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_COMPLETE);
	zassert_equal(scan_snapshot().scan_count, 2);
	zassert_false(zf_wifi_scan_active(), "a burst of link events must not hide scan completion");
	zassert_equal(-ESTALE, zf_wifi_scan_entry(scan_generation - 1, 0, entry_ssid, &entry_length, &entry_rssi,
						  &entry_security));
	zassert_ok(zf_wifi_scan_entry(scan_generation, 0, entry_ssid, &entry_length, &entry_rssi, &entry_security));
	zassert_equal(entry_length, 7);
	zassert_mem_equal(entry_ssid, "partial", 7);
	zassert_equal(entry_rssi, -30);
	zassert_ok(zf_wifi_scan_entry(scan_generation, 1, entry_ssid, &entry_length, &entry_rssi, &entry_security));
	zassert_equal(entry_length, 4);
	zassert_mem_equal(entry_ssid, "weak", 4);
	zassert_equal(entry_rssi, -70);
	zassert_equal(-EINVAL, zf_wifi_scan_entry(scan_generation, 2, entry_ssid, &entry_length, &entry_rssi,
						  &entry_security));
	finish_request();

	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, 0, &weak_result);
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	zassert_equal(scan_snapshot().scan_count, 1, "a new scan must discard previous results");
	zassert_equal(-ESTALE, zf_wifi_scan_entry(scan_generation, 0, entry_ssid, &entry_length, &entry_rssi,
						  &entry_security));
	scan_generation = scan_snapshot().scan_generation;
	zassert_ok(zf_wifi_scan_entry(scan_generation, 0, entry_ssid, &entry_length, &entry_rssi, &entry_security));
	zassert_equal(entry_length, 4);
	zassert_mem_equal(entry_ssid, "weak", 4);
	zassert_equal(entry_rssi, -70);
	finish_request();

	zf_app_lock();
	zassert_ok(zf_wifi_scan_start());
	zf_app_unlock();
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, 0, &scan_result);
	success.status = -EIO;
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_FAILED);
	zassert_equal(scan_snapshot().scan_count, 0, "failed scans must discard partial results");
	finish_request();

	zf_app_lock();
	zassert_ok(zf_wifi_scan_start());
	zf_app_unlock();
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	int64_t scan_deadline = zf_wifi_next_deadline();

	zassert_true(scan_deadline > k_uptime_get() && scan_deadline != INT64_MAX);
	k_sleep(K_TIMEOUT_ABS_MS(scan_deadline + 1));
	zassert_equal(zf_wifi_next_deadline(), scan_deadline, "a blocking scan must retain its overdue timeout");
	zf_wifi_poll();
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_FAILED);
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "a consumed scan timeout must not spin");
	zf_app_lock();
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "do not replace a scan whose driver is still active");
	zf_app_unlock();
	success.status = 0;
	report_scan(iface, success.status, NULL);
	for (int i = 0; i < 100 && zf_wifi_scan_active(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_FAILED, "late completion must not publish the timed-out scan");
	finish_request();

	zf_app_lock();
	zassert_ok(zf_wifi_scan_start());
	zf_app_unlock();
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	finish_request();
}

ZTEST(wifi_worker, test_malformed_scan_result_fails_after_driver_completion)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_status success = {.status = 0};
	struct wifi_scan_result result = {.ssid = "valid", .ssid_length = 5, .rssi = -40};

	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, 0, &result);
	k_sem_reset(&service_wakeup);
	report_scan(iface, -EIO, &result);
	zassert_ok(k_sem_take(&service_wakeup, K_SECONDS(1)));
	zf_wifi_poll();
	zassert_equal(scan_snapshot().scan_state, ZF_SCAN_RUNNING);
	zassert_equal(-EBUSY, zf_wifi_scan_start(), "driver completion is still pending");

	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_FAILED);
	zassert_equal(0, scan_snapshot().scan_count);
	finish_request();

	zassert_ok(zf_wifi_scan_start());
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	report_scan(iface, 0, &result);
	report_scan(iface, success.status, NULL);
	poll_scan_for(ZF_SCAN_COMPLETE);
	zassert_equal(1, scan_snapshot().scan_count);
	finish_request();
}

ZTEST(wifi_worker, test_dhcp_and_interface_loss_during_leave)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_status success = {.status = 0};

	start_test();
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_CONNECT_RESULT, iface, &success, sizeof(success));
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_equal(wifi_state(), 4, "association alone must not mark a join successful");
	zassert_false(zf_wifi_test_joined());
	set_station("candidate", WIFI_STATE_COMPLETED);
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	finish_request();
	poll_for(5);
	zassert_true(zf_wifi_test_joined());
	disconnect_uncertain = true;
	unsigned int queries_before_leave = status_queries;

	zf_app_lock();
	zf_wifi_test_cancel();
	zf_app_unlock();
	for (int i = 0; i < 100 && disconnected == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnected, 1);
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	for (int i = 0; i < 100 && status_queries == queries_before_leave; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(status_queries > queries_before_leave);
	zf_wifi_poll();
	zassert_equal(zf_wifi_test_start(), -EBUSY, "interface-down during disconnect still requires cleanup");
	zassert_equal(zf_wifi_scan_start(), -EBUSY);
	disconnect_uncertain = false;
	int64_t leave_retry = zf_wifi_next_deadline();

	zassert_true(leave_retry > k_uptime_get() && leave_retry != INT64_MAX);
	k_sleep(K_TIMEOUT_ABS_MS(leave_retry + 1));
	zf_wifi_poll();
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_equal(disconnected, 2);
}

ZTEST(wifi_worker, test_cancel_blocked_join_and_replace)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_status success = {.status = 0};
	struct wifi_status failed_connect = {.status = -EIO};

	connect_error = -ETIMEDOUT;
	start_test();
	zf_app_lock();
	zf_wifi_test_cancel();
	zassert_equal(zf_wifi_test_start(), -EBUSY,
		      "a replacement must wait until the canceled driver connection is quiescent");
	zf_app_unlock();
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &success, sizeof(success));
	struct wifi_status late_disconnect = {.status = -EIO};

	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &late_disconnect,
					sizeof(late_disconnect));
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_equal(zf_wifi_test_start(), -EBUSY, "a late event must not release undispatched cleanup");
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "cleanup must also exclude scans");
	zassert_equal(disconnected, 0, "cleanup must wait for the blocking request to return");
	zassert_equal(zf_wifi_next_deadline(), INT64_MAX, "a canceled join must wait for its worker, not spin");
	unsigned int queries_before_cleanup = status_queries;

	disconnect_uncertain = true;
	finish_request();
	connect_error = 0;
	for (int i = 0; i < 100 && status_queries == queries_before_cleanup; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(status_queries > queries_before_cleanup);
	zf_wifi_poll();
	zassert_equal(zf_wifi_test_start(), -EBUSY, "interface-down cleanup requires a successful disconnect event");
	zassert_equal(zf_wifi_scan_start(), -EBUSY);
	zassert_true(zf_wifi_next_deadline() > k_uptime_get(), "uncertain cleanup must retain its paced retry");
	disconnect_uncertain = false;
	settings_ssid = expected_ssid = "replacement";
	settings_password = expected_password = "new-password";
	int start_status = -EBUSY;
	for (int i = 0; i < 1200 && start_status == -EBUSY; ++i) {
		zf_wifi_poll();
		zf_app_lock();
		start_status = zf_wifi_test_start();
		zf_app_unlock();
		if (start_status == -EBUSY) {
			k_sleep(K_MSEC(5));
		}
	}
	zassert_ok(start_status, "start %d, scan active %d, scan state %u", start_status, zf_wifi_scan_active(),
		   scan_snapshot().scan_state);
	zf_wifi_poll();
	zassert_ok(k_sem_take(&entered, K_SECONDS(1)));
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_CONNECT_RESULT, iface, &failed_connect, sizeof(failed_connect));
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &success, sizeof(success));
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	for (int i = 0; i < 10; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(zf_wifi_test_active(), "late AIROC results must not terminate the replacement");
	finish_request();
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_false(zf_wifi_test_joined(), "a late DHCP event must not join an unassociated replacement");
	set_station("replacement", WIFI_STATE_COMPLETED);
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	poll_for(5);
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &late_disconnect,
					sizeof(late_disconnect));
	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_CONNECT_RESULT, iface, &failed_connect, sizeof(failed_connect));
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_true(zf_wifi_test_joined());

	settings_ssid = expected_ssid = "open";
	settings_password = expected_password = "";
	zassert_ok(zf_wifi_test_start());
	uint8_t generation = scan_snapshot().test_generation;

	settings_ssid = "edited-after-admission";
	settings_password = "edited-password";
	zassert_equal(-EBUSY, zf_wifi_test_start(), "a queued request cannot be replaced");
	zassert_equal(generation, scan_snapshot().test_generation);
	int ready = -EAGAIN;

	for (int i = 0; i < 100 && ready != 0; ++i) {
		zf_wifi_poll();
		ready = k_sem_take(&entered, K_NO_WAIT);
		k_sleep(K_MSEC(5));
	}
	zassert_ok(ready, "a joined link must be released before its replacement starts");
	zassert_equal(disconnected, 3);
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	net_if_flag_set(iface, NET_IF_UP);
	net_if_flag_set(iface, NET_IF_RUNNING);
	finish_request();
	set_station("open", WIFI_STATE_COMPLETED);
	net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, iface);
	poll_for(ZF_WIFI_TEST_JOINED);
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_true(zf_wifi_test_joined(), "a delayed leave must not stop the new link");
	zassert_equal(disconnected, 3);
	net_if_flag_clear(iface, NET_IF_RUNNING);
	zf_wireless_t joined = scan_snapshot();

	zassert_equal(joined.ssid_length, 4);
	zassert_mem_equal(joined.ssid, "open", joined.ssid_length, "report the admitted pair, not later cache edits");

	unsigned int leaves_before = disconnected;

	zf_wifi_test_cancel();
	for (int i = 0; i < 100 && disconnected == leaves_before; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnected, leaves_before + 1);
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
}

ZTEST(wifi_worker, test_failed_join_and_delayed_interface_loss)
{
	struct net_if *iface = net_if_get_default();
	unsigned int leaves_before;

	connect_error = -EIO;
	start_test();
	leaves_before = disconnected;
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	station_status.state = WIFI_STATE_DISCONNECTED;
	finish_request();
	zf_wifi_poll();
	zassert_equal(zf_wifi_scan_start(), -EBUSY, "failed worker result must not release interface cleanup");
	for (int i = 0; i < 100 && wifi_state() != ZF_WIFI_TEST_FAILED; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnected, leaves_before,
		      "current down state confirms cleanup without replaying disconnect");
	zassert_equal(wifi_state(), ZF_WIFI_TEST_FAILED);

	start_test();
	station_status.state = WIFI_STATE_DISCONNECTED;
	finish_request();
	poll_for(ZF_WIFI_TEST_FAILED);
	leaves_before = disconnected;
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_equal(disconnected, leaves_before,
		      "a delayed event after confirmed cleanup must not reopen the interface");
	net_mgmt_event_notify(NET_EVENT_IF_DOWN, iface);
	k_sleep(K_MSEC(20));
	for (int i = 0; i < 20; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnected, leaves_before, "late interface loss must not reopen completed cleanup");
}

ZTEST(wifi_worker, test_unavailable_cached_pair_preserves_current_result)
{
	zf_wireless_t before = scan_snapshot();
	const char *ssid = settings_ssid;

	settings_busy = true;
	zassert_equal(-EAGAIN, zf_wifi_test_start());
	settings_busy = false;
	settings_ssid = "";
	zassert_equal(-EINVAL, zf_wifi_test_start());
	settings_ssid = ssid;
	zf_wireless_t after = scan_snapshot();

	zassert_equal(before.test_generation, after.test_generation);
	zassert_equal(before.wifi_state, after.wifi_state);
	zassert_equal(before.detail, after.detail);
	zassert_equal(before.ssid_length, after.ssid_length);
	zassert_mem_equal(before.ssid, after.ssid, sizeof(before.ssid));
}

ZTEST(wifi_worker, test_output_validation_does_not_mutate_results)
{
	zf_wireless_t status = {.wifi_state = 99, .ssid_length = 7};
	bool configured = true;

	zassert_equal(zf_wifi_status(NULL, &configured), -EINVAL);
	zassert_true(configured);
	zassert_equal(zf_wifi_status(&status, NULL), -EINVAL);
	zassert_equal(status.wifi_state, 99);
	zassert_equal(status.ssid_length, 7);
	zassert_equal(zf_wifi_scan_entry(0, 0, NULL, NULL, NULL, NULL), -EINVAL);
}

ZTEST(wifi_worker, test_status_clears_reused_wifi_outputs)
{
	zf_wireless_t status = {
		.wifi_state = ZF_WIFI_CONNECTED,
		.detail = ZF_WIRELESS_DETAIL_RADIO,
		.ble_state = ZF_BLE_CONNECTED,
		.flags = 0xAA,
		.ipv4 = {192, 0, 2, 1},
		.ssid_length = 4,
		.ssid = {'o', 'l', 'd', '!'},
		.scan_state = ZF_SCAN_COMPLETE,
		.scan_generation = 9,
		.scan_count = 4,
		.test_generation = 3,
		.staged_state = 0x05,
	};
	bool configured;
	const char *ssid = settings_ssid;

	settings_ssid = "";
	zassert_ok(zf_wifi_status(&status, &configured));
	settings_ssid = ssid;
	zassert_false(configured);
	zassert_equal(status.ipv4[0], 0);
	zassert_equal(status.ipv4[1], 0);
	zassert_equal(status.ipv4[2], 0);
	zassert_equal(status.ipv4[3], 0);
	zassert_mem_equal(status.ssid, (uint8_t[ZF_SSID_MAX_BYTES]){0}, ZF_SSID_MAX_BYTES);
	zassert_equal(status.scan_count, 0);
	zassert_equal(status.detail, ZF_WIRELESS_DETAIL_RADIO);
	zassert_equal(status.ble_state, ZF_BLE_CONNECTED);
	zassert_equal(status.flags, 0xAA);
	zassert_equal(status.staged_state, 0x05);
}

ZTEST(wifi_worker, test_worker_submission_failure_scrubs_credentials)
{
	zassert_true(zf_wifi_station_worker_test_failure_scrubs_network());
}

ZTEST_SUITE(wifi_worker, NULL, worker_setup, worker_before, NULL, NULL);
