#include <zephyr/ztest.h>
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

ZTEST(wifi_policy, test_link_work_phase_selects_one_exclusive_operation)
{
	zassert_equal(ZF_WIFI_LINK_ACTION_NONE,
			  zf_wifi_policy_link_work_action(ZF_WIFI_LINK_WORK_IDLE));
	zassert_equal(ZF_WIFI_LINK_ACTION_LEAVE,
			  zf_wifi_policy_link_work_action(ZF_WIFI_LINK_WORK_LEAVE));
	zassert_equal(ZF_WIFI_LINK_ACTION_VERIFY_UP,
			  zf_wifi_policy_link_work_action(ZF_WIFI_LINK_WORK_VERIFY_UP));
	zassert_equal(ZF_WIFI_LINK_ACTION_VERIFY_DOWN,
			  zf_wifi_policy_link_work_action(ZF_WIFI_LINK_WORK_VERIFY_DOWN));
}

ZTEST(wifi_policy, test_driver_operation_is_blocked_by_pending_scan_or_connection_quarantine)
{
	zassert_true(zf_wifi_policy_driver_operation_available(false, false));
	zassert_false(zf_wifi_policy_driver_operation_available(true, false));
	zassert_false(zf_wifi_policy_driver_operation_available(false, true));
}

ZTEST_SUITE(wifi_policy, NULL, NULL, NULL, NULL, NULL);
