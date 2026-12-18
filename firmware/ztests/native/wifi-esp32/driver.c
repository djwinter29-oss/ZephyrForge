/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

K_SEM_DEFINE(received, 0, 1);
static zf_wifi_driver_event_t last_event;
static int last_status;
static uint8_t last_ssid[ZF_SSID_MAX_BYTES];
static uint8_t last_ssid_length;
static int8_t last_rssi;
static uint8_t last_security;

#include "../wifi/scan_device.h"

static int start_radio_scan(void)
{
	return 0;
}

int net_mgmt_NET_REQUEST_WIFI_CONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(iface);
	ARG_UNUSED(data);
	ARG_UNUSED(size);
	return -ENOTSUP;
}

int net_mgmt_NET_REQUEST_WIFI_DISCONNECT(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	return net_mgmt_NET_REQUEST_WIFI_CONNECT(request, iface, data, size);
}

int net_mgmt_NET_REQUEST_WIFI_IFACE_STATUS(uint64_t request, struct net_if *iface, void *data, size_t size)
{
	return net_mgmt_NET_REQUEST_WIFI_CONNECT(request, iface, data, size);
}

static void capture_event(zf_wifi_driver_event_t event, int status)
{
	last_event = event;
	last_status = status;
	k_sem_give(&received);
}

static void capture_scan(const uint8_t *ssid, uint8_t length, int8_t rssi, uint8_t security)
{
	zassert_true(length <= sizeof(last_ssid));
	memcpy(last_ssid, ssid, length);
	last_ssid_length = length;
	last_rssi = rssi;
	last_security = security;
	k_sem_give(&received);
}

static void *setup(void)
{
	struct net_if *iface = net_if_get_default();

	zassert_not_null(iface);
	zf_wifi_driver_listen(iface, capture_event, capture_scan);
	return NULL;
}

static void expect_event(zf_wifi_driver_event_t event, int status)
{
	zassert_ok(k_sem_take(&received, K_SECONDS(1)), "missing normalized event %d", event);
	zassert_equal(last_event, event);
	zassert_equal(last_status, status);
}

static void expect_request_result(zf_wifi_driver_event_t event, int status)
{
	if (IS_ENABLED(CONFIG_WIFI_AIROC)) {
		zassert_equal(k_sem_take(&received, K_MSEC(20)), -EAGAIN, "duplicate synchronous result");
	} else {
		expect_event(event, status);
	}
}

static void notify(uint64_t event, int status)
{
	struct wifi_status info = {.status = status};

	net_mgmt_event_notify_with_info(event, net_if_get_default(), &info, sizeof(info));
}

ZTEST(wifi_driver_events, test_failed_connect_does_not_require_a_disconnect_event)
{
	const int failures[] = {
		WIFI_STATUS_CONN_FAIL, WIFI_STATUS_CONN_WRONG_PASSWORD, WIFI_STATUS_CONN_AP_NOT_FOUND, -EIO,
	};

	for (size_t i = 0; i < ARRAY_SIZE(failures); ++i) {
		notify(NET_EVENT_WIFI_CONNECT_RESULT, failures[i]);
		expect_request_result(ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED, failures[i]);
	}
}

ZTEST(wifi_driver_events, test_success_waits_for_the_vendor_completion_signal)
{
	notify(NET_EVENT_WIFI_CONNECT_RESULT, WIFI_STATUS_CONN_SUCCESS);
	if (IS_ENABLED(CONFIG_WIFI_AIROC)) {
		zassert_equal(k_sem_take(&received, K_MSEC(20)), -EAGAIN, "association is not DHCP completion");
		net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, net_if_get_default());
	}
	expect_event(ZF_WIFI_DRIVER_EVENT_UP, 0);
}

ZTEST(wifi_driver_events, test_disconnect_reasons_confirm_link_loss)
{
	const int reasons[] = {
		WIFI_REASON_DISCONN_SUCCESS, WIFI_REASON_DISCONN_UNSPECIFIED, WIFI_REASON_DISCONN_USER_REQUEST,
		WIFI_REASON_DISCONN_AP_LEAVING, WIFI_REASON_DISCONN_INACTIVITY,
	};

	for (size_t i = 0; i < ARRAY_SIZE(reasons); ++i) {
		notify(NET_EVENT_WIFI_DISCONNECT_RESULT, reasons[i]);
		expect_request_result(ZF_WIFI_DRIVER_EVENT_DISCONNECTED, 0);
	}
}

ZTEST(wifi_driver_events, test_disconnect_errors_and_unknown_reasons_remain_uncertain)
{
	const int errors[] = {-EIO, -EAGAIN, 1234};

	for (size_t i = 0; i < ARRAY_SIZE(errors); ++i) {
		notify(NET_EVENT_WIFI_DISCONNECT_RESULT, errors[i]);
		expect_request_result(ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED, errors[i]);
	}
}

ZTEST(wifi_driver_events, test_missing_or_short_status_is_not_success)
{
	const uint64_t events[] = {NET_EVENT_WIFI_CONNECT_RESULT, NET_EVENT_WIFI_DISCONNECT_RESULT};
	const zf_wifi_driver_event_t expected[] = {
		ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED, ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED,
	};
	uint8_t short_status = 0;

	for (size_t i = 0; i < ARRAY_SIZE(events); ++i) {
		net_mgmt_event_notify(events[i], net_if_get_default());
		expect_request_result(expected[i], -EIO);
		net_mgmt_event_notify_with_info(events[i], net_if_get_default(), &short_status, sizeof(short_status));
		expect_request_result(expected[i], -EIO);
	}
}

ZTEST(wifi_driver_events, test_scan_security_mapping)
{
	const struct {
		enum wifi_security_type source;
		uint8_t expected;
	} cases[] = {
		{WIFI_SECURITY_TYPE_NONE, 0},
		{WIFI_SECURITY_TYPE_WEP, ZF_WIFI_SECURITY_PRIVACY},
		{WIFI_SECURITY_TYPE_WPA_PSK, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_WPA},
		{WIFI_SECURITY_TYPE_PSK, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_PSK_SHA256, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_WPA_AUTO_PERSONAL, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_SAE, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_SAE_H2E, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_SAE_AUTO, ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN},
		{WIFI_SECURITY_TYPE_EAP, ZF_WIFI_SECURITY_PRIVACY},
		{WIFI_SECURITY_TYPE_UNKNOWN, ZF_WIFI_SECURITY_PRIVACY},
	};
	struct wifi_scan_result result = {.ssid = "test", .ssid_length = 4, .rssi = -42};

	zassert_ok(zf_wifi_driver_request(ZF_WIFI_DRIVER_SCAN, net_if_get_default(), NULL));
	for (size_t i = 0; i < ARRAY_SIZE(cases); ++i) {
		result.security = cases[i].source;
		report_scan(net_if_get_default(), 0, &result);
		zassert_ok(k_sem_take(&received, K_SECONDS(1)));
		zassert_equal(4, last_ssid_length);
		zassert_mem_equal("test", last_ssid, 4);
		zassert_equal(-42, last_rssi);
		zassert_equal(cases[i].expected, last_security);
	}
	memset(result.ssid, 'x', ZF_SSID_MAX_BYTES);
	result.ssid_length = ZF_SSID_MAX_BYTES;
	report_scan(net_if_get_default(), 0, &result);
	zassert_ok(k_sem_take(&received, K_SECONDS(1)));
	zassert_equal(ZF_SSID_MAX_BYTES, last_ssid_length);
	zassert_mem_equal(result.ssid, last_ssid, ZF_SSID_MAX_BYTES);
	report_scan(net_if_get_default(), 0, NULL);
	expect_event(ZF_WIFI_DRIVER_EVENT_SCAN_DONE, 0);
}

ZTEST(wifi_driver_events, test_malformed_scan_results_report_invalid_without_completion)
{
	struct wifi_scan_result result = {.ssid_length = ZF_SSID_MAX_BYTES + 1};

	zassert_ok(zf_wifi_driver_request(ZF_WIFI_DRIVER_SCAN, net_if_get_default(), NULL));
	report_scan(net_if_get_default(), -EIO, &result);
	expect_event(ZF_WIFI_DRIVER_EVENT_SCAN_INVALID, -EIO);
	report_scan(net_if_get_default(), 0, &result);
	expect_event(ZF_WIFI_DRIVER_EVENT_SCAN_INVALID, -EBADMSG);
	report_scan(net_if_get_default(), 0, NULL);
	expect_event(ZF_WIFI_DRIVER_EVENT_SCAN_DONE, 0);
}

ZTEST(wifi_driver_events, test_scan_burst_delivered_before_completion)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_scan_result result = {.ssid = "test", .ssid_length = 4};

	zassert_ok(zf_wifi_driver_request(ZF_WIFI_DRIVER_SCAN, iface, NULL));
	for (int i = 0; i < 64; ++i) {
		result.rssi = -i;
		report_scan(iface, 0, &result);
		zassert_ok(k_sem_take(&received, K_NO_WAIT));
		zassert_equal(last_rssi, -i);
	}
	report_scan(iface, 0, NULL);
	expect_event(ZF_WIFI_DRIVER_EVENT_SCAN_DONE, 0);
}

ZTEST_SUITE(wifi_driver_events, NULL, setup, NULL, NULL, NULL);
