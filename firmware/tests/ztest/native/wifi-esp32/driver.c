/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_nm.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/ztest.h>

K_SEM_DEFINE(received, 0, 1);
static zf_wifi_driver_link_event_t last_link_event;
static int last_scan_status;
static uint8_t last_ssid[ZF_SSID_MAX_BYTES];
static uint8_t last_ssid_length;
static int8_t last_rssi;
static uint8_t last_security;

#include "../wifi/scan_device.h"

static unsigned int manager_scan_requests;
static unsigned int late_manager_scan_requests;
static unsigned int manager_connect_requests;
static unsigned int manager_disconnect_requests;
static unsigned int manager_status_requests;

static int manager_scan(const struct device *dev, struct net_if *iface,
			struct wifi_scan_params *params, scan_result_cb_t callback)
{
	++manager_scan_requests;
	return radio_scan(dev, iface, params, callback);
}

static int late_manager_scan(const struct device *dev, struct net_if *iface,
			     struct wifi_scan_params *params,
			     scan_result_cb_t callback)
{
	++late_manager_scan_requests;
	return radio_scan(dev, iface, params, callback);
}

static int unsupported_connect(const struct device *dev, struct net_if *iface,
			       struct wifi_connect_req_params *params)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(params);
	++manager_connect_requests;
	return -ENOTSUP;
}

static int unsupported_disconnect(const struct device *dev, struct net_if *iface)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	++manager_disconnect_requests;
	return -ENOTSUP;
}

static int unsupported_status(const struct device *dev, struct net_if *iface,
			      struct wifi_iface_status *status)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(status);
	++manager_status_requests;
	return -ENOTSUP;
}

static const struct wifi_mgmt_ops manager_ops = {
	.scan = manager_scan,
	.connect = unsupported_connect,
	.disconnect = unsupported_disconnect,
	.iface_status = unsupported_status,
};
DEFINE_WIFI_NM_INSTANCE(test_wifi_nm, &manager_ops);
static const struct wifi_mgmt_ops no_scan_ops = {
	.connect = unsupported_connect,
	.disconnect = unsupported_disconnect,
	.iface_status = unsupported_status,
};
DEFINE_WIFI_NM_INSTANCE(test_no_scan_nm, &no_scan_ops);
static const struct wifi_mgmt_ops no_connect_ops = {
	.scan = manager_scan,
	.disconnect = unsupported_disconnect,
	.iface_status = unsupported_status,
};
DEFINE_WIFI_NM_INSTANCE(test_no_connect_nm, &no_connect_ops);
static const struct wifi_mgmt_ops no_disconnect_ops = {
	.scan = manager_scan,
	.connect = unsupported_connect,
	.iface_status = unsupported_status,
};
DEFINE_WIFI_NM_INSTANCE(test_no_disconnect_nm, &no_disconnect_ops);
static const struct wifi_mgmt_ops no_status_ops = {
	.scan = manager_scan,
	.connect = unsupported_connect,
	.disconnect = unsupported_disconnect,
};
DEFINE_WIFI_NM_INSTANCE(test_no_status_nm, &no_status_ops);
static const struct wifi_mgmt_ops late_manager_ops = {
	.scan = late_manager_scan,
	.connect = unsupported_connect,
	.disconnect = unsupported_disconnect,
	.iface_status = unsupported_status,
};
DEFINE_WIFI_NM_INSTANCE(test_late_nm, &late_manager_ops);

static int start_radio_scan(void)
{
	return 0;
}

static void capture_link(zf_wifi_driver_link_event_t event)
{
	last_link_event = event;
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

static void capture_scan_error(int status)
{
	last_scan_status = status;
	k_sem_give(&received);
}

static void capture_scan_done(int status)
{
	last_scan_status = status;
	k_sem_give(&received);
}

static void *setup(void)
{
	struct net_if *iface = net_if_get_default();
	static struct wifi_nm_instance *const incomplete[] = {
		&WIFI_NM_NAME(test_no_scan_nm), &WIFI_NM_NAME(test_no_connect_nm),
		&WIFI_NM_NAME(test_no_disconnect_nm), &WIFI_NM_NAME(test_no_status_nm),
	};

	zassert_not_null(iface);
	zf_wifi_network_t preinit_network = {.auth = ZF_WIFI_AUTH_OPEN, .ssid = "test", .ssid_length = 4};
	zf_wifi_driver_link_t preinit_state = ZF_WIFI_DRIVER_LINK_READY;

	zassert_equal(zf_wifi_driver_connect(&preinit_network), -EINVAL);
	zassert_equal(zf_wifi_driver_disconnect(), -EINVAL);
	zassert_equal(zf_wifi_driver_scan(), -EINVAL);
	zassert_equal(zf_wifi_driver_status(&preinit_state), -EINVAL);
	zassert_equal(preinit_state, ZF_WIFI_DRIVER_LINK_READY);
	zassert_equal(zf_wifi_driver_init(NULL, capture_link, capture_scan, capture_scan_error,
					  capture_scan_done), -EINVAL);
	zassert_equal(zf_wifi_driver_init(iface, NULL, capture_scan, capture_scan_error,
					  capture_scan_done), -EINVAL);
	for (size_t i = 0; i < ARRAY_SIZE(incomplete); ++i) {
		zassert_ok(wifi_nm_register_mgd_iface(incomplete[i], iface));
		zassert_equal(zf_wifi_driver_init(iface, capture_link, capture_scan, capture_scan_error,
						  capture_scan_done), -ENOTSUP);
		zassert_ok(wifi_nm_unregister_mgd_iface(incomplete[i], iface));
	}
	zassert_ok(wifi_nm_register_mgd_iface(&WIFI_NM_NAME(test_wifi_nm), iface));
	zassert_ok(zf_wifi_driver_init(iface, capture_link, capture_scan, capture_scan_error,
				       capture_scan_done));
	zassert_equal(zf_wifi_driver_init(iface, capture_link, capture_scan, capture_scan_error,
					  capture_scan_done), -EALREADY);
	return NULL;
}

static void expect_link_event(zf_wifi_driver_link_event_t event)
{
	zassert_ok(k_sem_take(&received, K_SECONDS(1)), "missing normalized event %d", event);
	zassert_equal(last_link_event, event);
}

static void expect_scan_status(int status)
{
	zassert_ok(k_sem_take(&received, K_SECONDS(1)), "missing scan status %d", status);
	zassert_equal(last_scan_status, status);
}

static void expect_link_result(void)
{
	if (IS_ENABLED(CONFIG_WIFI_AIROC)) {
		zassert_equal(k_sem_take(&received, K_MSEC(20)), -EAGAIN, "duplicate synchronous result");
	} else {
		expect_link_event(ZF_WIFI_DRIVER_EVENT_LINK_CHANGED);
	}
}

static void notify(uint64_t event, int status)
{
	struct wifi_status info = {.status = status};

	net_mgmt_event_notify_with_info(event, net_if_get_default(), &info, sizeof(info));
}

ZTEST(wifi_driver_events, test_link_results_are_untyped_verification_hints)
{
	const int failures[] = {
		WIFI_STATUS_CONN_FAIL, WIFI_STATUS_CONN_WRONG_PASSWORD, WIFI_STATUS_CONN_AP_NOT_FOUND, -EIO,
	};

	for (size_t i = 0; i < ARRAY_SIZE(failures); ++i) {
		notify(NET_EVENT_WIFI_CONNECT_RESULT, failures[i]);
		expect_link_result();
	}
}

ZTEST(wifi_driver_events, test_success_waits_for_the_vendor_completion_signal)
{
	notify(NET_EVENT_WIFI_CONNECT_RESULT, WIFI_STATUS_CONN_SUCCESS);
	if (IS_ENABLED(CONFIG_WIFI_AIROC)) {
		zassert_equal(k_sem_take(&received, K_MSEC(20)), -EAGAIN, "association is not DHCP completion");
		net_mgmt_event_notify(NET_EVENT_IPV4_DHCP_BOUND, net_if_get_default());
	}
	expect_link_event(ZF_WIFI_DRIVER_EVENT_LINK_CHANGED);
}

ZTEST(wifi_driver_events, test_standard_requests_use_registered_manager)
{
	zf_wifi_network_t network = {.auth = ZF_WIFI_AUTH_OPEN, .ssid = "test", .ssid_length = 4};
	zf_wifi_driver_link_t state;

	zassert_equal(zf_wifi_driver_connect(&network), -ENOTSUP);
	zassert_equal(zf_wifi_driver_disconnect(), -ENOTSUP);
	zassert_equal(zf_wifi_driver_status(&state), -ENOTSUP);
	zassert_equal(manager_connect_requests, 1);
	zassert_equal(manager_disconnect_requests, 1);
	zassert_equal(manager_status_requests, 1);
}

ZTEST(wifi_driver_events, test_disconnect_reasons_request_verification)
{
	const int reasons[] = {
		WIFI_REASON_DISCONN_SUCCESS, WIFI_REASON_DISCONN_UNSPECIFIED, WIFI_REASON_DISCONN_USER_REQUEST,
		WIFI_REASON_DISCONN_AP_LEAVING, WIFI_REASON_DISCONN_INACTIVITY,
	};

	for (size_t i = 0; i < ARRAY_SIZE(reasons); ++i) {
		notify(NET_EVENT_WIFI_DISCONNECT_RESULT, reasons[i]);
		expect_link_result();
	}
}

ZTEST(wifi_driver_events, test_disconnect_errors_request_verification)
{
	const int errors[] = {-EIO, -EAGAIN, 1234};

	for (size_t i = 0; i < ARRAY_SIZE(errors); ++i) {
		notify(NET_EVENT_WIFI_DISCONNECT_RESULT, errors[i]);
		expect_link_result();
	}
}

ZTEST(wifi_driver_events, test_missing_or_short_status_requests_verification)
{
	const uint64_t events[] = {NET_EVENT_WIFI_CONNECT_RESULT, NET_EVENT_WIFI_DISCONNECT_RESULT};
	uint8_t short_status = 0;

	for (size_t i = 0; i < ARRAY_SIZE(events); ++i) {
		net_mgmt_event_notify(events[i], net_if_get_default());
		expect_link_result();
		net_mgmt_event_notify_with_info(events[i], net_if_get_default(), &short_status, sizeof(short_status));
		expect_link_result();
	}
}

ZTEST(wifi_driver_events, test_scan_security_mapping)
{
	unsigned int scans_before = manager_scan_requests;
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

	zassert_ok(zf_wifi_driver_scan());
	zassert_equal(manager_scan_requests, scans_before + 1,
		      "scan must use the registered network manager");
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
	expect_scan_status(0);
}

ZTEST(wifi_driver_events, test_scan_routing_stays_fixed_after_initialization)
{
	struct net_if *iface = net_if_get_default();
	struct wifi_scan_result result = {.ssid = "late", .ssid_length = 4};
	unsigned int scans_before = manager_scan_requests;

	zassert_ok(wifi_nm_unregister_mgd_iface(&WIFI_NM_NAME(test_wifi_nm), iface));
	zassert_ok(wifi_nm_register_mgd_iface(&WIFI_NM_NAME(test_late_nm), iface));
	zassert_ok(zf_wifi_driver_scan());
	report_scan(iface, 0, &result);
	zassert_ok(k_sem_take(&received, K_SECONDS(1)));
	report_scan(iface, 0, NULL);
	expect_scan_status(0);
	zassert_equal(manager_scan_requests, scans_before + 1);
	zassert_equal(late_manager_scan_requests, 0);
	zassert_ok(wifi_nm_unregister_mgd_iface(&WIFI_NM_NAME(test_late_nm), iface));
	zassert_ok(wifi_nm_register_mgd_iface(&WIFI_NM_NAME(test_wifi_nm), iface));
}

ZTEST(wifi_driver_events, test_malformed_scan_results_report_invalid_without_completion)
{
	unsigned int scans_before = manager_scan_requests;
	struct wifi_scan_result result = {.ssid_length = ZF_SSID_MAX_BYTES + 1};

	zassert_ok(zf_wifi_driver_scan());
	zassert_equal(manager_scan_requests, scans_before + 1);
	report_scan(net_if_get_default(), -EIO, &result);
	expect_scan_status(-EIO);
	report_scan(net_if_get_default(), -EBADMSG, &result);
	expect_scan_status(-EBADMSG);
	report_scan(net_if_get_default(), 0, &result);
	expect_scan_status(-EBADMSG);
	report_scan(net_if_get_default(), 0, NULL);
	expect_scan_status(0);
}

ZTEST(wifi_driver_events, test_scan_burst_delivered_before_completion)
{
	unsigned int scans_before = manager_scan_requests;
	struct net_if *iface = net_if_get_default();
	struct wifi_scan_result result = {.ssid = "test", .ssid_length = 4};

	zassert_ok(zf_wifi_driver_scan());
	zassert_equal(manager_scan_requests, scans_before + 1);
	for (int i = 0; i < 64; ++i) {
		result.rssi = -i;
		report_scan(iface, 0, &result);
		zassert_ok(k_sem_take(&received, K_NO_WAIT));
		zassert_equal(last_rssi, -i);
	}
	report_scan(iface, 0, NULL);
	expect_scan_status(0);
}

ZTEST_SUITE(wifi_driver_events, NULL, setup, NULL, NULL, NULL);
