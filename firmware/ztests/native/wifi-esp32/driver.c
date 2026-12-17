/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

K_SEM_DEFINE(received, 0, 1);
static zf_wifi_driver_event_t last_event;
static int last_status;

static void iface_init(struct net_if *iface)
{
	net_if_flag_set(iface, NET_IF_NO_AUTO_START);
}

static const struct net_if_api iface_api = {.init = iface_init};
NET_DEVICE_INIT(wifi_test, "wifi_test", NULL, NULL, NULL, NULL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
		&iface_api, DUMMY_L2, NET_L2_GET_CTX_TYPE(DUMMY_L2), 1500);

static void capture_event(zf_wifi_driver_event_t event, int status)
{
	last_event = event;
	last_status = status;
	k_sem_give(&received);
}

static void ignore_scan(const uint8_t *ssid, uint8_t length, int8_t rssi, uint8_t security)
{
	ARG_UNUSED(ssid);
	ARG_UNUSED(length);
	ARG_UNUSED(rssi);
	ARG_UNUSED(security);
	zassert_unreachable("unexpected scan result");
}

static void *setup(void)
{
	struct net_if *iface = net_if_get_default();

	zassert_not_null(iface);
	zf_wifi_driver_listen(iface, capture_event, ignore_scan);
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

ZTEST_SUITE(wifi_driver_events, NULL, setup, NULL, NULL, NULL);
