#include <zephyr/ztest.h>
#include "protocol/management_protocol.h"
#include "wifi/wifi_policy.h"

ZTEST(wifi_policy, test_confirmed_down_selects_owner_specific_terminal_action)
{
	zassert_equal(ZF_WIFI_POLICY_FAIL_TEST,
			  zf_wifi_policy_link_down(ZF_WIFI_OWNER_TEST, ZF_WIFI_COMMAND_TESTING));
	zassert_equal(ZF_WIFI_POLICY_TEST_LINK_LOST,
			  zf_wifi_policy_link_down(ZF_WIFI_OWNER_TEST, ZF_WIFI_COMMAND_JOINED));
	zassert_equal(ZF_WIFI_POLICY_RETRY_SAVED,
			  zf_wifi_policy_link_down(ZF_WIFI_OWNER_SAVED, ZF_WIFI_COMMAND_IDLE));
	zassert_equal(ZF_WIFI_POLICY_RELEASE,
			  zf_wifi_policy_link_down(ZF_WIFI_OWNER_NONE, ZF_WIFI_COMMAND_IDLE));
}

ZTEST(wifi_policy, test_candidate_command_is_in_progress_while_queued_or_joining)
{
	zassert_true(zf_wifi_policy_test_in_progress(ZF_WIFI_COMMAND_QUEUED));
	zassert_true(zf_wifi_policy_test_in_progress(ZF_WIFI_COMMAND_TESTING));
	zassert_false(zf_wifi_policy_test_in_progress(ZF_WIFI_COMMAND_IDLE));
	zassert_false(zf_wifi_policy_test_in_progress(ZF_WIFI_COMMAND_JOINED));
	zassert_false(zf_wifi_policy_test_in_progress(ZF_WIFI_COMMAND_FAILED));
}

ZTEST(wifi_policy, test_driver_operation_is_blocked_by_pending_scan_or_connection_quarantine)
{
	zassert_true(zf_wifi_policy_driver_operation_available(false, false));
	zassert_false(zf_wifi_policy_driver_operation_available(true, false));
	zassert_false(zf_wifi_policy_driver_operation_available(false, true));
}

ZTEST(wifi_policy, test_scan_lifecycle_quarantines_timeout_until_late_completion)
{
	zf_wifi_scan_policy_t scan = {0};

	zassert_true(zf_wifi_scan_policy_start(&scan));
	zassert_equal(scan.generation, 1);
	zassert_equal(scan.state, ZF_SCAN_RUNNING);
	zassert_false(zf_wifi_scan_policy_start(&scan));
	zassert_false(zf_wifi_scan_policy_timeout(&scan, 1000), "pending scans have no deadline");
	zf_wifi_scan_policy_dispatch(&scan, 100);
	zassert_false(zf_wifi_scan_policy_timeout(&scan, 99));
	zassert_true(zf_wifi_scan_policy_timeout(&scan, 100));
	zassert_equal(scan.state, ZF_SCAN_FAILED);
	zassert_equal(scan.driver, ZF_WIFI_SCAN_DRIVER_QUARANTINED);
	zassert_false(zf_wifi_scan_policy_start(&scan));
	zassert_false(zf_wifi_scan_policy_finish(&scan, true), "late success cannot publish a timed-out scan");
	zassert_equal(scan.driver, ZF_WIFI_SCAN_DRIVER_IDLE);
	zassert_equal(scan.state, ZF_SCAN_FAILED);
	zassert_true(zf_wifi_scan_policy_start(&scan));
	zassert_equal(scan.generation, 2);
	zf_wifi_scan_policy_dispatch(&scan, 200);
	zassert_true(zf_wifi_scan_policy_finish(&scan, true));
	zassert_equal(scan.state, ZF_SCAN_COMPLETE);
	zassert_false(zf_wifi_scan_policy_finish(&scan, false), "duplicate completion must not change the result");
}

ZTEST(wifi_policy, test_scan_failure_and_generation_wrap)
{
	zf_wifi_scan_policy_t scan = {.generation = UINT16_MAX};

	zassert_true(zf_wifi_scan_policy_start(&scan));
	zassert_equal(scan.generation, 1);
	zassert_false(zf_wifi_scan_policy_finish(&scan, true), "completion cannot release a pending scan");
	zf_wifi_scan_policy_dispatch(&scan, 100);
	zassert_true(zf_wifi_scan_policy_finish(&scan, false));
	zassert_equal(scan.state, ZF_SCAN_FAILED);
	zassert_equal(scan.driver, ZF_WIFI_SCAN_DRIVER_IDLE);
}

ZTEST_SUITE(wifi_policy, NULL, NULL, NULL, NULL, NULL);
