/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Wi-Fi station: saved-network join with paced retries, candidate tests and scans (Report 12, opcodes 9-12).
 *
 * Uses Zephyr net_mgmt. Link notifications trigger verification in zf_wifi_poll(); driver requests
 * run on a dedicated queue so scans and joins never block the application loop or hold its lock.
 */
#include "wifi/wifi.h"
#include "wifi/wifi_station_internal.h"
#include "wifi/wifi_station_settings.h"
#include "platform/settings.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>

#if IS_ENABLED(CONFIG_ZF_WIFI)
#include "wifi/wifi_driver.h"
#include "wifi/wifi_scan_table.h"
#include "app/runtime.h"

#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/sys/atomic.h>
#endif

#if IS_ENABLED(CONFIG_ZF_WIFI)

LOG_MODULE_REGISTER(zf_wifi, LOG_LEVEL_INF);

#define CONNECT_TIMEOUT_MS 30000
#define RETRY_DELAY_MS 5000
#define RETRY_MAX_MS 60000
#define VERIFY_RETRY_MS 1000
#define LINK_CHECK_MS 5000
#define LINK_RECOVERY_MS 10000
#define LEAVE_TIMEOUT_MS 5000

static atomic_t link_hint_pending;
static atomic_t scan_done_pending = ATOMIC_INIT(0);
static atomic_t scan_done_status;
enum link_hint request_link_hint;

struct net_if *iface;

/* Poll consumes this result before another link can start. A new scan can be admitted before then. */
struct request_result request_result;

bool saved_enabled;
/* A failure may have detail zero; negative means no outstanding saved-network failure. */
int saved_failure = -1;
int64_t retry_at = INT64_MAX;
static int64_t retry_delay = RETRY_DELAY_MS;

enum link link;
enum owner owner;
static int64_t link_deadline = INT64_MAX;
/* INT64_MAX means no current-state observation is scheduled. */
static int64_t link_verify_at = INT64_MAX;
static uint8_t connect_detail;

/* Retained Feature 12 outcome; TESTING is queued until the explicit request owns the link. */
uint8_t test_state;
uint8_t join_detail;
zf_wifi_network_t test;
uint8_t test_generation;

/** Scan lifecycle; wifi_lock protects both lifecycle and result table. */
struct scan_policy scan_policy;

static bool scan_running(void)
{
	return scan_policy.phase == SCAN_QUEUED || scan_policy.phase == SCAN_ACTIVE;
}

bool zf_wifi_station_scan_driver_busy(void)
{
	return scan_running() || scan_policy.phase == SCAN_QUARANTINED;
}

static bool link_stopping(void)
{
	return link == LINK_STOPPING || link == LINK_LEAVING;
}

bool zf_wifi_station_radio_busy(void)
{
	return test_state == ZF_WIFI_TESTING || zf_wifi_station_scan_driver_busy() || link_stopping() ||
	       atomic_get(&link_hint_pending) == LINK_HINT_INTERFACE_DOWN ||
	       request_link_hint == LINK_HINT_INTERFACE_DOWN;
}

static void saved_failed(uint8_t detail, int64_t now)
{
	saved_failure = detail;
	retry_at = now + retry_delay;
	retry_delay = MIN(retry_delay * 2, RETRY_MAX_MS);
}

/* DOWN has no owner. CONNECTING and UP have a profile. Cleanup retains that profile
 * only when its outcome still depends on the disconnect. */
static void set_link(enum link phase, enum owner profile, int64_t deadline)
{
	if (phase == LINK_CONNECTING) {
		connect_detail = ZF_WIRELESS_DETAIL_NONE;
	}
	if (phase != link) {
		link_verify_at = INT64_MAX;
	}
	link = phase;
	owner = profile;
	link_deadline = deadline;
	if (phase == LINK_DOWN || phase == LINK_CONNECTING) {
		atomic_set(&link_hint_pending, LINK_HINT_NONE);
	}
}

/* Detach the profile without restarting cleanup already in progress. */
void zf_wifi_station_release_link(void)
{
	if (link_stopping()) {
		set_link(link, ZF_WIFI_OWNER_NONE, link_deadline);
	} else if (link != LINK_DOWN) {
		set_link(LINK_STOPPING, ZF_WIFI_OWNER_NONE, 0);
	}
}

void zf_wifi_station_resume_saved_network(int64_t now)
{
	saved_failure = -1;
	retry_delay = RETRY_DELAY_MS;
	retry_at = saved_enabled ? now : INT64_MAX;
}

static void fail_test(uint8_t detail, int64_t now)
{
	test_state = ZF_WIFI_TEST_FAILED;
	join_detail = detail;
	memset(test.password, 0, sizeof(test.password));
	zf_wifi_station_release_link();
	zf_wifi_station_resume_saved_network(now);
	LOG_WRN("Wi-Fi test failed (detail %u)", detail);
}

static void verify_disconnect(int64_t now)
{
	set_link(LINK_LEAVING, owner, now + LEAVE_TIMEOUT_MS);
	link_verify_at = 0;
}

static void link_up(int64_t now)
{
	set_link(LINK_UP, owner, INT64_MAX);
	link_verify_at = now + LINK_CHECK_MS;
	if (owner == ZF_WIFI_OWNER_TEST) {
		test_state = ZF_WIFI_TEST_JOINED;
		join_detail = ZF_WIRELESS_DETAIL_NONE;
		LOG_INF("Wi-Fi test joined");
	} else {
		saved_failure = -1;
		retry_delay = RETRY_DELAY_MS;
		LOG_INF("Wi-Fi connected");
	}
}

/** Finish a rejected join or confirmed disconnect, reporting the previous owner's outcome once. */
static void link_down(int64_t now, uint8_t detail)
{
	enum owner previous = owner;

	set_link(LINK_DOWN, ZF_WIFI_OWNER_NONE, INT64_MAX);
	if (previous == ZF_WIFI_OWNER_TEST && test_state == ZF_WIFI_TESTING) {
		fail_test(detail, now);
	} else if (previous == ZF_WIFI_OWNER_TEST && test_state == ZF_WIFI_TEST_JOINED) {
		test_state = ZF_WIFI_TEST_FAILED;
		join_detail = ZF_WIRELESS_DETAIL_LINK_LOST;
		saved_failed(ZF_WIRELESS_DETAIL_NONE, now);
		LOG_WRN("Test Wi-Fi link lost");
	} else if (previous == ZF_WIFI_OWNER_SAVED) {
		saved_failed(detail, now);
		LOG_WRN("Wi-Fi link down");
	}
}

static void finish_scan(int status)
{
	if (scan_policy.phase == SCAN_QUARANTINED) {
		scan_policy.phase = SCAN_FAILED;
		return;
	}
	if (scan_policy.phase != SCAN_ACTIVE) {
		return;
	}
	if (status == 0 && scan_policy.invalid_result) {
		status = -EBADMSG;
	}
	scan_policy.phase = status == 0 ? SCAN_COMPLETE : SCAN_FAILED;
	if (status != 0) {
		zf_wifi_scan_table_reset();
		LOG_WRN("Wi-Fi scan failed: %d", status);
		return;
	}
}

static void driver_link_event(zf_wifi_driver_link_event_t event)
{
	if (event == ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN) {
		atomic_set(&link_hint_pending, LINK_HINT_INTERFACE_DOWN);
	} else {
		atomic_val_t expected = LINK_HINT_NONE;

		(void)atomic_cas(&link_hint_pending, expected, LINK_HINT_CHANGED);
	}
	zf_app_wakeup();
}

static void driver_scan_error(int status)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_policy.phase == SCAN_ACTIVE) {
		scan_policy.invalid_result = true;
	}
	k_mutex_unlock(&wifi_lock);
	LOG_WRN("Invalid Wi-Fi scan result: %d", status);
	zf_app_wakeup();
}

static void driver_scan_done(int status)
{
	atomic_set(&scan_done_status, status);
	atomic_set(&scan_done_pending, 1);
	zf_app_wakeup();
}

static void driver_scan_result(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security)
{
	int err = 0;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_policy.phase == SCAN_ACTIVE) {
		err = zf_wifi_scan_table_add(ssid, ssid_length, rssi, security);
	}
	k_mutex_unlock(&wifi_lock);
	if (err) {
		LOG_WRN("Ignoring invalid Wi-Fi scan result: %d", err);
	}
}

static void apply_events(bool joining)
{
	if (joining) {
		return;
	}
	if (link == LINK_DOWN) {
		atomic_set(&link_hint_pending, LINK_HINT_NONE);
		return;
	}
	/* Keep the strongest hint until a status request can distinguish delayed events from current state. */
	if (atomic_get(&link_hint_pending) != LINK_HINT_NONE) {
		link_verify_at = 0;
	}
}

static void recover_established_link(int64_t now)
{
	if (link_deadline == INT64_MAX) {
		link_deadline = now + LINK_RECOVERY_MS;
	}
	link_verify_at = now + VERIFY_RETRY_MS;
}

static void restore_link_hint(enum link_hint hint)
{
	atomic_val_t expected = LINK_HINT_NONE;

	(void)atomic_cas(&link_hint_pending, expected, hint);
	if (hint == LINK_HINT_INTERFACE_DOWN && atomic_get(&link_hint_pending) == LINK_HINT_CHANGED) {
		atomic_set(&link_hint_pending, hint);
	}
}

static void apply_status_result(int64_t now, int status, zf_wifi_driver_link_t observed,
				enum link_hint hint)
{
	if (link_verify_at == 0) {
		/* A newer notification requested another observation while this query was running. */
		restore_link_hint(hint);
		return;
	}
	if (status != 0) {
		restore_link_hint(hint);
		if (link == LINK_CONNECTING || link == LINK_UP) {
			recover_established_link(now);
		} else if (link == LINK_LEAVING) {
			verify_disconnect(now);
		}
		return;
	}
	if (observed == ZF_WIFI_DRIVER_LINK_READY) {
		if (link == LINK_CONNECTING) {
			link_up(now);
		} else if (link == LINK_UP) {
			link_deadline = INT64_MAX;
			link_verify_at = now + LINK_CHECK_MS;
		} else if (link == LINK_LEAVING) {
			set_link(LINK_STOPPING, owner, now);
		}
	} else if (observed == ZF_WIFI_DRIVER_LINK_DOWN) {
		if (link == LINK_CONNECTING) {
			link_down(now, connect_detail);
		} else if (link == LINK_UP || link == LINK_LEAVING) {
			link_down(now, ZF_WIRELESS_DETAIL_NONE);
		}
	} else if (link == LINK_CONNECTING) {
		if (hint == LINK_HINT_INTERFACE_DOWN) {
			set_link(LINK_STOPPING, owner, now);
		} else {
			link_verify_at = now + VERIFY_RETRY_MS;
		}
	} else if (link == LINK_UP) {
		if (hint == LINK_HINT_INTERFACE_DOWN) {
			set_link(LINK_STOPPING, owner, now);
		} else {
			recover_established_link(now);
		}
	} else if (link == LINK_LEAVING) {
		set_link(LINK_STOPPING, owner, now);
	}
}

static void apply_disconnect_result(int64_t now, int status)
{
	if (link != LINK_LEAVING) {
		return;
	}
	if (status != 0) {
		LOG_WRN("Wi-Fi disconnect request failed: %d", status);
	}
	verify_disconnect(now);
}

static void apply_connect_result(int64_t now, int status)
{
	if (link != LINK_CONNECTING) {
		return;
	}
	if (status != 0) {
		LOG_WRN("Wi-Fi connect request was not accepted: %d", status);
		connect_detail = status == -ETIMEDOUT ? ZF_WIRELESS_DETAIL_TIMEOUT : ZF_WIRELESS_DETAIL_NONE;
	}
	/* Acceptance and rejection alone cannot prove disassociation; observe current state. */
	link_verify_at = now;
}

static void apply_scan_result(const struct request_result *result)
{
	if (result->status != 0 && result->scan_generation == scan_policy.generation &&
	    scan_policy.phase == SCAN_ACTIVE) {
		finish_scan(result->status);
	}
}

static void apply_request_result(int64_t now)
{
	struct request_result result = request_result;

	if (result.action == DRIVER_NONE) {
		return;
	}
	request_result.action = DRIVER_NONE;
	if (result.action == DRIVER_STATUS) {
		request_link_hint = LINK_HINT_NONE;
	}
	switch (result.action) {
	case DRIVER_STATUS:
		apply_status_result(now, result.status, result.link, result.hint);
		break;
	case DRIVER_DISCONNECT:
		apply_disconnect_result(now, result.status);
		break;
	case DRIVER_CONNECT:
		apply_connect_result(now, result.status);
		break;
	case DRIVER_SCAN:
		apply_scan_result(&result);
		break;
	default:
		break;
	}
}

static void apply_link_timeouts(int64_t now)
{
	if (link == LINK_LEAVING && now >= link_deadline) {
		LOG_WRN("Wi-Fi disconnect not confirmed; checking interface state");
		verify_disconnect(now);
	}
	if (link == LINK_CONNECTING && now >= link_deadline) {
		if (owner == ZF_WIFI_OWNER_TEST) {
			fail_test(ZF_WIRELESS_DETAIL_TIMEOUT, now);
		} else if (owner == ZF_WIFI_OWNER_SAVED) {
			zf_wifi_station_release_link();
			saved_failed(ZF_WIRELESS_DETAIL_TIMEOUT, now);
			LOG_WRN("Wi-Fi connect timed out");
		}
	}
	if (link == LINK_UP && now >= link_deadline) {
		LOG_WRN("Wi-Fi association lost preferred IPv4; cleaning up");
		set_link(LINK_STOPPING, owner, now);
	}
}

static void apply_scan_timeout(int64_t now)
{
	if (scan_running() && now >= scan_policy.deadline_ms) {
		bool dispatched = scan_policy.phase == SCAN_ACTIVE;

		scan_policy.phase = dispatched ? SCAN_QUARANTINED : SCAN_FAILED;
		zf_wifi_scan_table_reset();
		LOG_ERR("Wi-Fi scan timed out %s", dispatched ? "with driver still active" : "before dispatch");
	}
}

static void apply_timeouts(int64_t now)
{
	apply_link_timeouts(now);
	apply_scan_timeout(now);
}

int zf_wifi_station_read_network(zf_wifi_network_t *network)
{
	int err = zf_settings_read_wifi(network->ssid, &network->ssid_length, network->password, NULL);

	if (err) {
		return err;
	}
	network->auth = network->password[0] ? ZF_WIFI_AUTH_PERSONAL : ZF_WIFI_AUTH_OPEN;
	return network->ssid_length ? 0 : -EINVAL;
}

static int64_t saved_join_deadline(void)
{
	return saved_enabled && !retry_blocked && iface && link == LINK_DOWN &&
		       !zf_wifi_station_radio_busy() ?
		       retry_at : INT64_MAX;
}

static enum driver_action start_connection(int64_t now, zf_wifi_network_t *network)
{
	enum owner next;

	if (test_state == ZF_WIFI_TESTING && link == LINK_DOWN) {
		*network = test;
		memset(test.password, 0, sizeof(test.password));
		next = ZF_WIFI_OWNER_TEST;
	} else if (now >= saved_join_deadline()) {
		int err = zf_wifi_station_read_network(network);

		saved_failure = -1;
		if (err) {
			retry_at = now + RETRY_DELAY_MS;
			return DRIVER_NONE;
		}
		next = ZF_WIFI_OWNER_SAVED;
	} else {
		return DRIVER_NONE;
	}
	retry_at = INT64_MAX;
	set_link(LINK_CONNECTING, next, now + CONNECT_TIMEOUT_MS);
	return DRIVER_CONNECT;
}

static enum driver_action next_action(int64_t now, zf_wifi_network_t *network)
{
	if (owner == ZF_WIFI_OWNER_SAVED && !link_stopping() &&
	    (test_state == ZF_WIFI_TESTING || (scan_policy.phase == SCAN_QUEUED && link == LINK_CONNECTING))) {
		zf_wifi_station_release_link();
		if (scan_policy.phase == SCAN_QUEUED) {
			retry_at = now;
		}
	}
	if (link == LINK_STOPPING) {
		if (now < link_deadline) {
			return DRIVER_NONE;
		}
		set_link(LINK_LEAVING, owner, now + LEAVE_TIMEOUT_MS);
		return DRIVER_DISCONNECT;
	}
	if (link != LINK_LEAVING && scan_policy.phase == SCAN_QUEUED) {
		scan_policy.phase = SCAN_ACTIVE;
		return DRIVER_SCAN;
	}
	if (now >= link_verify_at) {
		link_verify_at = INT64_MAX;
		return DRIVER_STATUS;
	}
	return start_connection(now, network);
}

void zf_wifi_poll(void)
{
	int64_t now = k_uptime_get();
	enum driver_action action;
	zf_wifi_network_t request_network = {0};

	k_mutex_lock(&wifi_lock, K_FOREVER);
	bool worker_busy = zf_wifi_station_worker_busy();

	apply_events(worker_busy && zf_wifi_station_worker_connecting() &&
		     request_result.action == DRIVER_NONE && link == LINK_CONNECTING);
	apply_request_result(now);
	if (atomic_cas(&scan_done_pending, 1, 0)) {
		finish_scan(atomic_get(&scan_done_status));
	}
	apply_timeouts(now);
	if (worker_busy) {
		k_mutex_unlock(&wifi_lock);
		return;
	}
	/* Only the idle worker's buffer is available for the next connection snapshot. */
	action = iface != NULL ? next_action(now, &request_network) : DRIVER_NONE;
	if (action != DRIVER_NONE) {
		enum link_hint hint = action == DRIVER_STATUS ?
			atomic_set(&link_hint_pending, LINK_HINT_NONE) : LINK_HINT_NONE;
		request_link_hint = hint;
		if (zf_wifi_station_worker_submit(action, &request_network, scan_policy.generation, hint) < 0) {
			LOG_ERR("Wi-Fi request queue unavailable");
			if (action == DRIVER_CONNECT) {
				memset(&request_network, 0, sizeof(request_network));
				link_down(now, ZF_WIRELESS_DETAIL_RADIO);
			} else if (action == DRIVER_SCAN) {
				finish_scan(-EIO);
			} else if (action == DRIVER_STATUS) {
				restore_link_hint(request_link_hint);
				request_link_hint = LINK_HINT_NONE;
				link_verify_at = now + VERIFY_RETRY_MS;
			} else {
				set_link(LINK_STOPPING, owner, link_deadline);
			}
		}
	}
	k_mutex_unlock(&wifi_lock);
}

int64_t zf_wifi_next_deadline(void)
{
	int64_t deadline = INT64_MAX;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	bool request_busy = zf_wifi_station_worker_busy();

	if (!request_busy) {
		deadline = MIN(saved_join_deadline(), link_verify_at);
	}
	if (link != LINK_STOPPING || !request_busy) {
		deadline = MIN(deadline, link_deadline);
	}
	if (scan_running()) {
		deadline = MIN(deadline, scan_policy.deadline_ms);
	}
	k_mutex_unlock(&wifi_lock);
	return deadline;
}

void zf_wifi_init(bool enabled)
{
	zf_app_lock();
	k_mutex_lock(&wifi_lock, K_FOREVER);
	atomic_set(&link_hint_pending, LINK_HINT_NONE);
	atomic_clear(&scan_done_pending);
	saved_enabled = enabled;
	retry_blocked = false;
	iface = net_if_get_first_wifi();
	if (iface == NULL) {
		saved_failure = ZF_WIRELESS_DETAIL_RADIO;
		k_mutex_unlock(&wifi_lock);
		zf_app_unlock();
		LOG_ERR("Wi-Fi interface unavailable");
		return;
	}
	zf_wifi_station_resume_saved_network(k_uptime_get());
	k_mutex_unlock(&wifi_lock);
	int err = zf_wifi_driver_init(iface, driver_link_event, driver_scan_result, driver_scan_error,
				      driver_scan_done);

	if (err != 0) {
		k_mutex_lock(&wifi_lock, K_FOREVER);
		iface = NULL;
		retry_at = INT64_MAX;
		saved_failure = ZF_WIRELESS_DETAIL_RADIO;
		k_mutex_unlock(&wifi_lock);
		LOG_ERR("Wi-Fi driver initialization failed: %d", err);
	}
	zf_app_unlock();
	zf_wifi_station_worker_start();
}
#endif
