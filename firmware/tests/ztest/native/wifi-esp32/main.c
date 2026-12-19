/* SPDX-License-Identifier: BSD-3-Clause */
#include "app/runtime.h"
#include "protocol/report_codec.h"
#include "platform/settings.h"
#include "bluetooth/ble_gatt.h"
#include "wifi/wifi.h"
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

K_MUTEX_DEFINE(app_mutex);
static struct wifi_iface_status station_status;
static unsigned int connect_requests;
static int connect_result;
static uint8_t last_connect_ssid_length;
static uint8_t last_connect_psk_length;
static unsigned int disconnect_requests;
static unsigned int status_queries;
static int disconnect_state = WIFI_STATE_DISCONNECTED;
static int disconnect_result = -1;
static int status_error;
static atomic_t verification_warnings;

static void capture_verification_warning(const struct log_backend *backend, union log_msg_generic *msg)
{
	const char *source = log_source_name_get(log_msg_get_domain(&msg->log), log_msg_get_source_id(&msg->log));

	ARG_UNUSED(backend);
	if (source != NULL && strcmp(source, "zf_wifi_driver") == 0 &&
	    log_msg_get_level(&msg->log) == LOG_LEVEL_WRN) {
		atomic_inc(&verification_warnings);
	}
}

static void capture_panic(const struct log_backend *backend)
{
	ARG_UNUSED(backend);
}

static const struct log_backend_api verification_log_api = {
	.process = capture_verification_warning,
	.panic = capture_panic,
};

LOG_BACKEND_DEFINE(verification_log, verification_log_api, false);

static void notify_connect_result(struct net_if *iface, int result)
{
	struct wifi_status status = {.status = result};

	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_CONNECT_RESULT, iface, &status, sizeof(status));
}

static void notify_disconnect_result(struct net_if *iface, int result)
{
	struct wifi_status status = {.status = result};

	net_mgmt_event_notify_with_info(NET_EVENT_WIFI_DISCONNECT_RESULT, iface, &status, sizeof(status));
}

static zf_wireless_t wireless_snapshot(void)
{
	zf_wireless_t status = {0};
	bool configured;

	zf_app_lock();
	(void)zf_wifi_status(&status, &configured);
	zf_app_unlock();
	return status;
}

static uint8_t wireless_state(void)
{
	return wireless_snapshot().wifi_state;
}

static struct net_if *wifi_iface;
static const char *settings_ssid = "candidate";
static const char *settings_password = "password";

#include "../wifi/scan_device.h"

void zf_app_lock(void) { zassert_ok(k_mutex_lock(&app_mutex, K_FOREVER)); }
void zf_app_unlock(void) { zassert_ok(k_mutex_unlock(&app_mutex)); }
void zf_app_wakeup(void) {}
int zf_settings_read_wifi(uint8_t *ssid, uint8_t *ssid_length, char *password, uint8_t *password_length)
{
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

struct net_if *zf_test_wifi_iface(void) { return wifi_iface; }

int net_mgmt_NET_REQUEST_WIFI_CONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	const struct wifi_connect_req_params *params = data;

	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(struct wifi_connect_req_params));
	zassert_not_null(data);
	last_connect_ssid_length = params->ssid_length;
	last_connect_psk_length = params->psk_length;
	++connect_requests;
	station_status.state = WIFI_STATE_ASSOCIATING;
	return connect_result;
}

static int start_radio_scan(void)
{
	return -ENOTSUP;
}

int net_mgmt_NET_REQUEST_WIFI_IFACE_STATUS(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	zassert_equal(size, sizeof(station_status));
	zassert_not_null(data);
	++status_queries;
	if (status_error != 0) {
		return status_error;
	}
	memcpy(data, &station_status, sizeof(station_status));
	return 0;
}

int net_mgmt_NET_REQUEST_WIFI_DISCONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(data);
	ARG_UNUSED(size);
	++disconnect_requests;
	station_status.state = disconnect_state;
	notify_disconnect_result(iface, disconnect_result);
	return 0;
}

static void *esp32_setup(void)
{
	wifi_iface = net_if_get_default();
	zassert_not_null(wifi_iface);
	zf_wifi_init(false);
	return NULL;
}

static void esp32_before(void *fixture)
{
	ARG_UNUSED(fixture);
	zf_wifi_test_cancel();
	disconnect_state = WIFI_STATE_DISCONNECTED;
	disconnect_result = 0;
	connect_result = 0;
	status_error = 0;
	for (int i = 0; i < 10; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	connect_requests = disconnect_requests = status_queries = 0;
}

ZTEST(wifi_esp32_lifecycle, test_driver_status_and_ipv4)
{
	const enum wifi_iface_state down_states[] = {
		WIFI_STATE_DISCONNECTED, WIFI_STATE_INTERFACE_DISABLED, WIFI_STATE_INACTIVE,
	};
	struct in_addr address;
	zf_wifi_driver_link_t observed;

	zassert_ok(net_addr_pton(AF_INET, "192.0.2.1", &address));
	for (size_t i = 0; i < ARRAY_SIZE(down_states); ++i) {
		station_status.state = down_states[i];
		zassert_ok(zf_wifi_driver_status(&observed));
		zassert_equal(observed, ZF_WIFI_DRIVER_LINK_DOWN);
		zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
		zassert_ok(zf_wifi_driver_status(&observed));
		zassert_equal(observed, ZF_WIFI_DRIVER_LINK_PENDING,
			      "a retained IPv4 address must prevent cleanup confirmation");
		zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
	}
	log_flush();
	log_backend_enable(&verification_log, NULL, LOG_LEVEL_WRN);
	station_status.state = WIFI_STATE_ASSOCIATING;
	zassert_ok(zf_wifi_driver_status(&observed));
	zassert_equal(observed, ZF_WIFI_DRIVER_LINK_PENDING);
	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(zf_wifi_driver_status(&observed));
	zassert_equal(observed, ZF_WIFI_DRIVER_LINK_ASSOCIATED);
	log_flush();
	zassert_equal(atomic_get(&verification_warnings), 0, "normal association and DHCP waits must not warn");
	status_error = -EAGAIN;
	observed = ZF_WIFI_DRIVER_LINK_READY;
	zassert_equal(zf_wifi_driver_status(&observed), -EAGAIN);
	zassert_equal(observed, ZF_WIFI_DRIVER_LINK_READY,
		      "failed observations must not modify the output state");
	log_flush();
	zassert_equal(atomic_get(&verification_warnings), 1, "an actual query error must still warn");
	log_backend_disable(&verification_log);
	zassert_equal(zf_wifi_driver_status(&observed), -EAGAIN, "a failed query must not confirm state");
}

ZTEST(wifi_esp32_lifecycle, test_driver_rejects_invalid_connect_profiles)
{
	zf_wifi_network_t network = {0};

	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	network.ssid_length = ZF_SSID_MAX_BYTES + 1;
	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	network.auth = (zf_wifi_auth_t)99;
	network.ssid_length = 1;
	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	network.ssid_length = ZF_SSID_MAX_BYTES;
	memset(network.ssid, 's', sizeof(network.ssid));
	memset(network.password, 'p', sizeof(network.password));
	network.auth = ZF_WIFI_AUTH_PERSONAL;
	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	network.password[7] = '\0';
	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	zassert_equal(0, connect_requests);

	network.password[0] = '\0';
	network.auth = ZF_WIFI_AUTH_OPEN;
	zassert_ok(zf_wifi_driver_connect(&network));
	zassert_equal(ZF_SSID_MAX_BYTES, last_connect_ssid_length);
	zassert_equal(0, last_connect_psk_length);
	memset(network.password, 'p', 8);
	network.password[8] = '\0';
	network.auth = ZF_WIFI_AUTH_PERSONAL;
	zassert_ok(zf_wifi_driver_connect(&network));
	network.auth = ZF_WIFI_AUTH_OPEN;
	zassert_equal(-EINVAL, zf_wifi_driver_connect(&network));
	network.auth = ZF_WIFI_AUTH_PERSONAL;
	zassert_equal(8, last_connect_psk_length);
	memset(network.password, 'p', sizeof(network.password) - 1);
	network.password[sizeof(network.password) - 1] = '\0';
	zassert_ok(zf_wifi_driver_connect(&network));
	zassert_equal(ZF_WIFI_PASSWORD_MAX, last_connect_psk_length);
	zassert_equal(3, connect_requests);
}

ZTEST(wifi_esp32_lifecycle, test_cancel_connecting_reconciles_esp32_disconnect_result)
{
	int admission = -EBUSY;

	disconnect_result = -1;
	zf_app_lock();
	zassert_ok(zf_wifi_test_start());
	zf_app_unlock();
	zf_wifi_poll();
	for (int i = 0; i < 100 && connect_requests == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 1, "candidate join should queue a driver connect");

	disconnect_state = WIFI_STATE_ASSOCIATED;
	zf_app_lock();
	zf_wifi_test_cancel();
	zf_app_unlock();
	zf_wifi_poll();
	for (int i = 0; i < 100 && disconnect_requests == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(disconnect_requests, 1);

	for (int i = 0; i < 100 && status_queries == 0; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zf_wifi_poll();
	zassert_true(status_queries > 0, "ambiguous disconnect must be reconciled using interface status");
	settings_ssid = "replacement";
	settings_password = "new-password";
	zf_app_lock();
	admission = zf_wifi_test_start();
	zf_app_unlock();
	zassert_equal(admission, -EBUSY, "an associated driver must remain quarantined");

	disconnect_state = WIFI_STATE_INACTIVE;
	for (int i = 0; i < 1400 && admission == -EBUSY; ++i) {
		zf_wifi_poll();
		zf_app_lock();
		admission = zf_wifi_test_start();
		zf_app_unlock();
		if (admission == -EBUSY) {
			k_sleep(K_MSEC(5));
		}
	}
	zassert_equal(admission, 0,
		      "inactive interface admission=%d, queries=%u, disconnects=%u",
		      admission, status_queries, disconnect_requests);
	zassert_equal(disconnect_requests, 2, "still-associated state must trigger a later disconnect attempt");

	zf_wifi_poll();
	station_status.state = WIFI_STATE_ASSOCIATED;
	notify_disconnect_result(wifi_iface, -1);
	notify_disconnect_result(wifi_iface, WIFI_REASON_DISCONN_USER_REQUEST);
	notify_connect_result(wifi_iface, WIFI_STATUS_CONN_AP_NOT_FOUND);
	unsigned int before = status_queries;

	for (int i = 0; i < 100 && status_queries == before; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zf_wifi_poll();
	zassert_true(status_queries > before);
	zassert_equal(disconnect_requests, 2, "stale events must not disconnect the replacement");
	zassert_true(zf_wifi_test_active());
	station_status.state = WIFI_STATE_DISCONNECTED;
	notify_connect_result(wifi_iface, WIFI_STATUS_CONN_AP_NOT_FOUND);
	for (int i = 0; i < 100 && zf_wifi_test_active(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_false(zf_wifi_test_active(), "a recovered disconnect must terminate the candidate");
	zassert_equal(wireless_state(), 6, "the failed candidate must leave a terminal result");
}

ZTEST(wifi_esp32_lifecycle, test_connected_scan_and_link_recovery)
{
	struct in_addr address;

	zf_app_lock();
	zassert_ok(zf_wifi_test_start());
	zf_app_unlock();
	unsigned int connects_before_join = connect_requests;
	zf_wifi_poll();
	for (int i = 0; i < 100 && connect_requests == connects_before_join; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, connects_before_join + 1, "replacement should queue a driver connect");
	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(net_addr_pton(AF_INET, "192.0.2.1", &address));
	zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
	notify_connect_result(wifi_iface, 0);
	for (int i = 0; i < 100 && zf_wifi_test_active(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_false(zf_wifi_test_active(), "candidate should reach the connected state");
	notify_connect_result(wifi_iface, WIFI_STATUS_CONN_AP_NOT_FOUND);
	k_sleep(K_MSEC(20));
	zf_wifi_poll();
	zassert_true(zf_wifi_test_joined(), "a stale join failure cannot revoke a verified link");

	unsigned int queries_before_burst = status_queries;

	for (unsigned int i = 0; i < 17; ++i) {
		notify_connect_result(wifi_iface, 0);
	}
	k_sleep(K_MSEC(5));
	zf_wifi_poll();
	for (int i = 0; i < 100 && status_queries == queries_before_burst; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(status_queries > queries_before_burst, "a link event burst must trigger verification");

	status_error = -ENOTCONN;
	queries_before_burst = status_queries;
	for (unsigned int i = 0; i < 17; ++i) {
		notify_connect_result(wifi_iface, 0);
	}
	k_sleep(K_MSEC(5));
	zf_wifi_poll();
	for (int i = 0; i < 100 && status_queries == queries_before_burst; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zf_wifi_poll();
	zassert_true(status_queries > queries_before_burst, "query error should exercise established-link recovery");
	zassert_equal(wireless_state(), 5, "a status-query error must not report a proven disconnect");

	unsigned int failed_query_count = status_queries;

	zassert_ok(zf_wifi_scan_start());
	for (int i = 0; i < 50 && zf_wifi_scan_active(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wireless_snapshot().scan_state, ZF_SCAN_FAILED,
		      "the unsupported scan must reach the driver before the next background retry");
	status_error = 0;
	for (int i = 0; i < 400 && status_queries == failed_query_count; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(status_queries > failed_query_count, "an uncertain established link must be rechecked");
	zassert_equal(wireless_state(), 5, "a later connected observation must retain the joined state");

	unsigned int queries_before_disconnect = status_queries;

	zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
	station_status.state = WIFI_STATE_DISCONNECTED;
	notify_disconnect_result(wifi_iface, WIFI_REASON_DISCONN_AP_LEAVING);
	for (int i = 0; i < 100 && wireless_state() != ZF_WIFI_TEST_FAILED; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zf_wireless_t snapshot = wireless_snapshot();

	zassert_equal(snapshot.wifi_state, ZF_WIFI_TEST_FAILED);
	zassert_equal(snapshot.detail, ZF_WIRELESS_DETAIL_LINK_LOST);
	zassert_true(status_queries > queries_before_disconnect, "even known reasons are untagged");
}

ZTEST(wifi_esp32_lifecycle, test_prompt_join_failure)
{
	unsigned int connects_before_join = connect_requests;

	zassert_ok(zf_wifi_test_start());
	for (int i = 0; i < 100 && connect_requests == connects_before_join; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, connects_before_join + 1);
	station_status.state = WIFI_STATE_DISCONNECTED;
	notify_connect_result(wifi_iface, WIFI_STATUS_CONN_AP_NOT_FOUND);
	for (int i = 0; i < 100 && zf_wifi_test_active(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zf_wireless_t snapshot = wireless_snapshot();
	zassert_equal(snapshot.wifi_state, ZF_WIFI_TEST_FAILED, "a failed event must not wait for the join timeout");
	zassert_equal(snapshot.detail, ZF_WIRELESS_DETAIL_NONE, "an explicit failure is not an elapsed timeout");
}

ZTEST(wifi_esp32_lifecycle, test_rejected_connect_reconciles_current_link)
{
	struct in_addr address;

	connect_result = -EAGAIN;
	zassert_ok(zf_wifi_test_start());
	for (int i = 0; i < 100 && !connect_requests; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 1);
	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(net_addr_pton(AF_INET, "192.0.2.8", &address));
	zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
	for (int i = 0; i < 100 && !zf_wifi_test_joined(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(zf_wifi_test_joined(), "request rejection must not override a current ready link");
	zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
}

ZTEST(wifi_esp32_lifecycle, test_established_link_without_ipv4_recovers_or_cleans_up)
{
	struct in_addr address;

	zassert_ok(zf_wifi_test_start());
	for (int i = 0; i < 100 && !connect_requests; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(net_addr_pton(AF_INET, "192.0.2.9", &address));
	zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
	notify_connect_result(wifi_iface, 0);
	for (int i = 0; i < 100 && !zf_wifi_test_joined(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(zf_wifi_test_joined());
	zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
	for (int i = 0; i < 2300 && zf_wifi_test_joined(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_false(zf_wifi_test_joined(), "an established association without IPv4 must not remain joined");
	zassert_equal(wireless_snapshot().detail, ZF_WIRELESS_DETAIL_LINK_LOST);
}

ZTEST(wifi_esp32_lifecycle, test_missing_link_notifications)
{
	struct in_addr address;

	zassert_ok(zf_wifi_test_start());
	for (int i = 0; i < 100 && !connect_requests; ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(connect_requests, 1);
	station_status.state = WIFI_STATE_COMPLETED;
	zassert_ok(net_addr_pton(AF_INET, "192.0.2.7", &address));
	zassert_not_null(net_if_ipv4_addr_add(wifi_iface, &address, NET_ADDR_MANUAL, 0));
	for (int i = 0; i < 300 && !zf_wifi_test_joined(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_true(zf_wifi_test_joined());
	zassert_true(net_if_ipv4_addr_rm(wifi_iface, &address));
	station_status.state = WIFI_STATE_DISCONNECTED;
	for (int i = 0; i < 1100 && zf_wifi_test_joined(); ++i) {
		zf_wifi_poll();
		k_sleep(K_MSEC(5));
	}
	zassert_equal(wireless_snapshot().detail, ZF_WIRELESS_DETAIL_LINK_LOST);
	zassert_equal(connect_requests, 1);
}

ZTEST_SUITE(wifi_esp32_lifecycle, NULL, esp32_setup, esp32_before, NULL, NULL);
