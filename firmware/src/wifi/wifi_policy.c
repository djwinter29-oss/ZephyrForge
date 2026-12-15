/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_policy.h"
#include "protocol/management_protocol.h"

zf_wifi_policy_down_action_t zf_wifi_policy_link_down(zf_wifi_owner_t owner, zf_wifi_command_t command)
{
	if (owner == ZF_WIFI_OWNER_TEST) {
		if (command == ZF_WIFI_COMMAND_TESTING) {
			return ZF_WIFI_POLICY_FAIL_TEST;
		}
		if (command == ZF_WIFI_COMMAND_JOINED) {
			return ZF_WIFI_POLICY_TEST_LINK_LOST;
		}
	}
	if (owner == ZF_WIFI_OWNER_SAVED) {
		return ZF_WIFI_POLICY_RETRY_SAVED;
	}
	return ZF_WIFI_POLICY_RELEASE;
}

bool zf_wifi_policy_test_in_progress(zf_wifi_command_t command)
{
	return command == ZF_WIFI_COMMAND_QUEUED || command == ZF_WIFI_COMMAND_TESTING;
}

bool zf_wifi_policy_driver_operation_available(bool scan_busy, bool connect_quarantined)
{
	return !scan_busy && !connect_quarantined;
}

bool zf_wifi_scan_policy_start(zf_wifi_scan_policy_t *scan)
{
	if (scan->driver != ZF_WIFI_SCAN_DRIVER_IDLE) {
		return false;
	}
	if (++scan->generation == 0) {
		++scan->generation;
	}
	scan->state = ZF_SCAN_RUNNING;
	scan->driver = ZF_WIFI_SCAN_DRIVER_PENDING;
	return true;
}

void zf_wifi_scan_policy_dispatch(zf_wifi_scan_policy_t *scan, int64_t deadline_ms)
{
	scan->driver = ZF_WIFI_SCAN_DRIVER_ACTIVE;
	scan->deadline_ms = deadline_ms;
}

bool zf_wifi_scan_policy_finish(zf_wifi_scan_policy_t *scan, bool success)
{
	if (scan->driver != ZF_WIFI_SCAN_DRIVER_ACTIVE && scan->driver != ZF_WIFI_SCAN_DRIVER_QUARANTINED) {
		return false;
	}
	scan->driver = ZF_WIFI_SCAN_DRIVER_IDLE;
	if (scan->state != ZF_SCAN_RUNNING) {
		return false;
	}
	scan->state = success ? ZF_SCAN_COMPLETE : ZF_SCAN_FAILED;
	return true;
}

bool zf_wifi_scan_policy_timeout(zf_wifi_scan_policy_t *scan, int64_t now_ms)
{
	if (scan->state != ZF_SCAN_RUNNING || scan->driver != ZF_WIFI_SCAN_DRIVER_ACTIVE ||
	    now_ms < scan->deadline_ms) {
		return false;
	}
	scan->state = ZF_SCAN_FAILED;
	scan->driver = ZF_WIFI_SCAN_DRIVER_QUARANTINED;
	return true;
}
