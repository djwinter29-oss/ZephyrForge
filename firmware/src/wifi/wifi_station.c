/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Wi-Fi station: saved-network join with paced retries, candidate tests and scans (Report 12, opcodes 9-12).
 *
 * Uses Zephyr net_mgmt. Driver events are queued by the callback and applied in zf_wifi_poll(); driver requests
 * run on a dedicated queue so scans and joins never block the application loop or hold its lock.
 */
#include "wifi/wifi.h"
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

static K_MUTEX_DEFINE(wifi_lock);
static bool retry_blocked;

int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length)
{
	uint8_t current[ZF_SSID_MAX_BYTES];
	uint8_t current_length;
	int err;

	if (length > ZF_SSID_MAX_BYTES || (!ssid && length)) {
		return -EINVAL;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_settings_read_wifi(current, &current_length, NULL, NULL);
	if (!err) {
		bool changed = length != current_length || (length && memcmp(ssid, current, length) != 0);

		if (!length) {
			err = zf_settings_clear_wifi();
		} else if (changed) {
			err = zf_settings_write_wifi(ssid, length, NULL, 0);
		}
		if (!err && changed) {
			retry_blocked = true;
		}
	}
	k_mutex_unlock(&wifi_lock);
	return err;
}

int zf_wifi_set_password(const uint8_t *password, uint8_t length)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);
	if (!err) {
		err = zf_settings_write_wifi(ssid, ssid_length, password, length);
	}
	if (!err) {
		retry_blocked = true;
	}
	k_mutex_unlock(&wifi_lock);
	return err;
}

void zf_wifi_settings_complete(int result)
{
	if (result == -EBUSY) {
		return;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	retry_blocked = result != 0;
	k_mutex_unlock(&wifi_lock);
}

#if IS_ENABLED(CONFIG_ZF_WIFI)

LOG_MODULE_REGISTER(zf_wifi, LOG_LEVEL_INF);

#define CONNECT_TIMEOUT_MS 30000
#define RETRY_DELAY_MS 5000
#define RETRY_MAX_MS 60000
#define VERIFY_RETRY_MS 1000
#define LEAVE_TIMEOUT_MS 5000

/** Link-machine state of the managed Wi-Fi interface. */
enum link {
	LINK_DOWN, /**< Associated with nothing. */
	LINK_CONNECTING, /**< A connect request is outstanding. */
	LINK_UP, /**< Association and a preferred IPv4 address were verified. */
	LINK_STOPPING, /**< Cleanup is queued; an earlier driver request may still be draining. */
	LINK_LEAVING, /**< A disconnect is outstanding. */
};

/** Profile currently owning the managed link. */
enum owner {
	ZF_WIFI_OWNER_NONE, /**< No operation owns the link. */
	ZF_WIFI_OWNER_SAVED, /**< Saved-network join or connection. */
	ZF_WIFI_OWNER_TEST, /**< Candidate join or connection. */
};

/** Scan lifecycle and retained result, including timed-out driver ownership. */
enum scan_phase {
	SCAN_IDLE, /**< No scan has been admitted. */
	SCAN_QUEUED, /**< Scan admitted but not dispatched. */
	SCAN_ACTIVE, /**< Scan dispatched to the driver. */
	SCAN_QUARANTINED, /**< Failed locally; driver completion is still pending. */
	SCAN_COMPLETE, /**< Driver finished successfully; sorted results are retained. */
	SCAN_FAILED, /**< Driver ownership released; no results are available. */
};

K_MSGQ_DEFINE(events, sizeof(zf_wifi_driver_event_t), 16, 4);
static atomic_t event_overflow_pending = ATOMIC_INIT(0);
static atomic_t scan_done_pending = ATOMIC_INIT(0);
static atomic_t scan_done_status;
static atomic_t interface_down_pending;

static struct net_if *iface;

/** Completion of the single outstanding driver request, protected by wifi_lock. */
struct request_result {
	zf_wifi_driver_action_t action; /**< Completed operation, or NONE after consumption. */
	uint32_t generation; /**< Connection, disconnect verification or scan generation. */
	int status; /**< Driver request result. */
};

/* Poll consumes the result before dispatching another request, so one slot cannot be overwritten. */
static struct request_result request_result;

static bool saved_enabled;
static uint8_t wifi_state;
static uint8_t saved_detail;
static int64_t retry_at = INT64_MAX;
static int64_t retry_delay = RETRY_DELAY_MS;

static enum link link;
static enum owner owner;
static int64_t link_deadline = INT64_MAX;
/* The link phase selects the verification direction; INT64_MAX means none is scheduled. */
static int64_t link_verify_at = INT64_MAX;
static uint32_t connection_generation;
static uint32_t disconnect_generation;
static bool interface_cleanup_pending;
/* A rejected join can return before Zephyr delivers its interface-down event. */
static bool failed_join_may_report_down;

/* Retained Feature 12 outcome; TESTING is queued until the explicit request owns the link. */
static uint8_t test_state;
static uint8_t join_detail;
static zf_wifi_network_t test;
static uint8_t test_generation;

/** Scan lifecycle; wifi_lock protects both lifecycle and result table. */
static struct {
	enum scan_phase phase; /**< Lifecycle phase and retained outcome. */
	int64_t deadline_ms; /**< Active scan deadline in monotonic milliseconds. */
	uint16_t generation; /**< Nonzero generation of the last admitted scan. */
} scan_policy;
static zf_wifi_scan_table_t scan;

static bool scan_driver_busy(void)
{
	return scan_policy.phase == SCAN_QUEUED || scan_policy.phase == SCAN_ACTIVE ||
	       scan_policy.phase == SCAN_QUARANTINED;
}

static bool link_stopping(void)
{
	return link == LINK_STOPPING || link == LINK_LEAVING;
}

static bool radio_busy(void)
{
	return test_state == ZF_WIFI_TESTING || scan_driver_busy() || link_stopping();
}

static void schedule_retry(int64_t now)
{
	retry_at = now + retry_delay;
	retry_delay = MIN(retry_delay * 2, RETRY_MAX_MS);
}

/* DOWN has no owner. CONNECTING and UP have a profile. Cleanup retains that profile
 * only when its outcome still depends on the disconnect. */
static void set_link(enum link phase, enum owner profile, int64_t deadline)
{
	if ((phase == LINK_DOWN && link != LINK_DOWN) || phase == LINK_CONNECTING) {
		failed_join_may_report_down = false;
	}
	if (phase != link) {
		link_verify_at = INT64_MAX;
	}
	link = phase;
	owner = profile;
	link_deadline = deadline;
	if (phase == LINK_DOWN) {
		interface_cleanup_pending = false;
	}
}

/* Detach the profile without restarting cleanup already in progress. */
static void release_link(void)
{
	if (link_stopping()) {
		set_link(link, ZF_WIFI_OWNER_NONE, link_deadline);
	} else if (link != LINK_DOWN) {
		set_link(LINK_STOPPING, ZF_WIFI_OWNER_NONE, 0);
	}
}

static void resume_saved_network(int64_t now)
{
	wifi_state = saved_enabled ? ZF_WIFI_CONNECTING : ZF_WIFI_OFF;
	retry_delay = RETRY_DELAY_MS;
	retry_at = saved_enabled ? now : INT64_MAX;
}

static void fail_test(uint8_t detail, int64_t now)
{
	test_state = ZF_WIFI_TEST_FAILED;
	join_detail = detail;
	memset(test.password, 0, sizeof(test.password));
	release_link();
	resume_saved_network(now);
	LOG_WRN("Wi-Fi test failed (detail %u)", detail);
}

static void saved_failed(uint8_t detail, int64_t now)
{
	wifi_state = ZF_WIFI_FAILED;
	saved_detail = detail;
	schedule_retry(now);
}

static void verify_disconnect(int64_t now)
{
	set_link(LINK_LEAVING, owner, now + LEAVE_TIMEOUT_MS);
	link_verify_at = 0;
}

static void link_up(void)
{
	set_link(LINK_UP, owner, INT64_MAX);
	if (owner == ZF_WIFI_OWNER_TEST) {
		test_state = ZF_WIFI_TEST_JOINED;
		join_detail = ZF_WIRELESS_DETAIL_NONE;
		LOG_INF("Wi-Fi test joined");
	} else {
		wifi_state = ZF_WIFI_CONNECTED;
		saved_detail = ZF_WIRELESS_DETAIL_NONE;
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
		wifi_state = saved_enabled ? ZF_WIFI_FAILED : ZF_WIFI_OFF;
		schedule_retry(now);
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
	scan_policy.phase = status == 0 ? SCAN_COMPLETE : SCAN_FAILED;
	if (status != 0) {
		scan.count = 0;
		LOG_WRN("Wi-Fi scan failed: %d", status);
		return;
	}
	zf_wifi_scan_table_sort(&scan);
}

static void driver_event(zf_wifi_driver_event_t event, int status)
{
	/* Neither completion nor a mandatory interface cleanup may be lost to queue overflow. */
	if (event == ZF_WIFI_DRIVER_EVENT_SCAN_DONE) {
		atomic_set(&scan_done_status, status);
		atomic_set(&scan_done_pending, 1);
	} else if (event == ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN) {
		atomic_set(&interface_down_pending, 1);
	} else if (k_msgq_put(&events, &event, K_NO_WAIT) != 0) {
		atomic_set(&event_overflow_pending, 1);
		LOG_ERR("Wi-Fi event queue full");
	}
	zf_app_wakeup();
}

static void driver_scan_result(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_policy.phase == SCAN_ACTIVE) {
		zf_wifi_scan_table_add(&scan, ssid, ssid_length, rssi, security);
	}
	k_mutex_unlock(&wifi_lock);
}

static void apply_events(int64_t now)
{
	zf_wifi_driver_event_t event;

	/* A failed join in this batch must not erase AIROC's requirement for a successful leave. */
	if (atomic_clear(&interface_down_pending) != 0 && (link != LINK_DOWN || failed_join_may_report_down)) {
		if (!link_stopping()) {
			set_link(LINK_STOPPING, owner, now);
		}
		failed_join_may_report_down = false;
		interface_cleanup_pending = true;
	}
	while (k_msgq_get(&events, &event, K_NO_WAIT) == 0) {
		switch (event) {
		case ZF_WIFI_DRIVER_EVENT_UP:
			if (link == LINK_CONNECTING && owner != ZF_WIFI_OWNER_NONE) {
				link_verify_at = 0;
			}
			break;
		case ZF_WIFI_DRIVER_EVENT_DISCONNECTED:
			/* An old event cannot confirm a leave that has not been dispatched. */
			if (link != LINK_STOPPING) {
				link_down(now, ZF_WIRELESS_DETAIL_NONE);
			}
			break;
		case ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED:
			if (link_stopping()) {
				break;
			} else if (owner == ZF_WIFI_OWNER_TEST && link == LINK_CONNECTING) {
				fail_test(ZF_WIRELESS_DETAIL_NONE, now);
			} else if (link == LINK_CONNECTING) {
				link_down(now, ZF_WIRELESS_DETAIL_NONE);
				failed_join_may_report_down = true;
			} else {
				link_down(now, ZF_WIRELESS_DETAIL_NONE);
			}
			break;
		case ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED:
			if (link != LINK_DOWN && link != LINK_STOPPING) {
				verify_disconnect(now);
			}
			break;
		default:
			break;
		}
	}
}

static void apply_request_result(int64_t now)
{
	struct request_result result = request_result;

	if (result.action == ZF_WIFI_DRIVER_NONE) {
		return;
	}
	request_result.action = ZF_WIFI_DRIVER_NONE;
	switch (result.action) {
	case ZF_WIFI_DRIVER_VERIFY_UP:
		if (result.generation == connection_generation && owner != ZF_WIFI_OWNER_NONE) {
			if (result.status == 0 && link == LINK_CONNECTING) {
				link_up();
			} else if (result.status == ZF_WIFI_DRIVER_LINK_DOWN && link == LINK_UP) {
				link_down(now, ZF_WIRELESS_DETAIL_NONE);
			} else if (result.status != 0 && (link == LINK_CONNECTING || link == LINK_UP)) {
				link_verify_at = now + VERIFY_RETRY_MS;
			}
		}
		break;
	case ZF_WIFI_DRIVER_VERIFY_DOWN:
		if (result.generation == disconnect_generation && link == LINK_LEAVING) {
			if (result.status == 0 && !interface_cleanup_pending) {
				link_down(now, ZF_WIRELESS_DETAIL_NONE);
			} else {
				set_link(LINK_STOPPING, owner, now + LEAVE_TIMEOUT_MS);
				if (result.status != 0) {
					LOG_WRN("Wi-Fi disconnect state is uncertain; retrying");
				}
			}
		}
		break;
	case ZF_WIFI_DRIVER_DISCONNECT:
		if (result.status != 0 && link == LINK_LEAVING) {
			verify_disconnect(now);
		}
		break;
	case ZF_WIFI_DRIVER_CONNECT:
		if (result.status != 0 && result.generation == connection_generation &&
		    link == LINK_CONNECTING && owner != ZF_WIFI_OWNER_NONE) {
			uint8_t detail = result.status == -ETIMEDOUT ? ZF_WIRELESS_DETAIL_TIMEOUT :
								      ZF_WIRELESS_DETAIL_NONE;

			link_down(now, detail);
			failed_join_may_report_down = true;
		}
		break;
	case ZF_WIFI_DRIVER_SCAN:
		if (result.status != 0 && result.generation == scan_policy.generation &&
		    scan_policy.phase == SCAN_ACTIVE) {
			finish_scan(result.status);
		}
		break;
	default:
		break;
	}
}

static void reconcile_event_overflow(void)
{
	if (atomic_clear(&event_overflow_pending) == 0) {
		return;
	}

	LOG_ERR("Wi-Fi event queue overflow; reconciling interface state");
	if (link == LINK_CONNECTING || link == LINK_UP || (link == LINK_LEAVING && !interface_cleanup_pending)) {
		link_verify_at = 0;
	}
}

static void apply_timeouts(int64_t now)
{
	if (link == LINK_LEAVING && now >= link_deadline) {
		LOG_WRN("Wi-Fi disconnect not confirmed; checking interface state");
		verify_disconnect(now);
	}
	if (link == LINK_CONNECTING && now >= link_deadline) {
		if (owner == ZF_WIFI_OWNER_TEST) {
			fail_test(ZF_WIRELESS_DETAIL_TIMEOUT, now);
		} else if (owner == ZF_WIFI_OWNER_SAVED) {
			release_link();
			saved_failed(ZF_WIRELESS_DETAIL_TIMEOUT, now);
			LOG_WRN("Wi-Fi connect timed out");
		}
	}
	if (scan_policy.phase == SCAN_ACTIVE && now >= scan_policy.deadline_ms) {
		scan_policy.phase = SCAN_QUARANTINED;
		scan.count = 0;
		LOG_ERR("Wi-Fi scan timed out; driver remains quarantined until completion or reboot");
	}
}

static void start_connect(enum owner next, int64_t now)
{
	if (++connection_generation == 0) {
		++connection_generation;
	}
	set_link(LINK_CONNECTING, next, now + CONNECT_TIMEOUT_MS);
}

static int read_network(zf_wifi_network_t *network)
{
	int err = zf_settings_read_wifi(network->ssid, &network->ssid_length, network->password, NULL);

	if (err) {
		return err;
	}
	return network->ssid_length ? 0 : -EINVAL;
}

/** Whether lifecycle ownership permits a saved-network attempt, independent of its retry timer. */
static bool saved_join_allowed(void)
{
	return saved_enabled && !retry_blocked && iface != NULL && owner == ZF_WIFI_OWNER_NONE && link == LINK_DOWN &&
	       test_state != ZF_WIFI_TESTING && !scan_driver_busy();
}

static zf_wifi_driver_action_t next_action(int64_t now, zf_wifi_network_t *network)
{
	enum owner next;

	if (owner == ZF_WIFI_OWNER_SAVED && !link_stopping() &&
	    (test_state == ZF_WIFI_TESTING || (scan_policy.phase == SCAN_QUEUED && link == LINK_CONNECTING))) {
		release_link();
		if (scan_policy.phase == SCAN_QUEUED) {
			retry_at = now;
		}
	}
	if (link == LINK_STOPPING) {
		if (now < link_deadline) {
			return ZF_WIFI_DRIVER_NONE;
		}
		set_link(LINK_LEAVING, owner, now + LEAVE_TIMEOUT_MS);
		return ZF_WIFI_DRIVER_DISCONNECT;
	}
	if (link_verify_at != INT64_MAX) {
		if (now < link_verify_at) {
			return ZF_WIFI_DRIVER_NONE;
		}
		link_verify_at = INT64_MAX;
		if (link == LINK_LEAVING) {
			if (++disconnect_generation == 0) {
				++disconnect_generation;
			}
			return ZF_WIFI_DRIVER_VERIFY_DOWN;
		}
		return ZF_WIFI_DRIVER_VERIFY_UP;
	}
	if (link == LINK_LEAVING) {
		return ZF_WIFI_DRIVER_NONE;
	}
	if (scan_policy.phase == SCAN_QUEUED) {
		scan_policy.phase = SCAN_ACTIVE;
		scan_policy.deadline_ms = now + ZF_WIFI_DRIVER_SCAN_TIMEOUT_MS;
		return ZF_WIFI_DRIVER_SCAN;
	}
	if (test_state == ZF_WIFI_TESTING && owner == ZF_WIFI_OWNER_NONE) {
		*network = test;
		memset(test.password, 0, sizeof(test.password));
		next = ZF_WIFI_OWNER_TEST;
	} else if (saved_join_allowed() && now >= retry_at) {
		int err = read_network(network);

		if (err) {
			wifi_state = err == -EINVAL ? ZF_WIFI_OFF : ZF_WIFI_CONNECTING;
			retry_at = now + RETRY_DELAY_MS;
			return ZF_WIFI_DRIVER_NONE;
		}
		wifi_state = ZF_WIFI_CONNECTING;
		next = ZF_WIFI_OWNER_SAVED;
	} else {
		return ZF_WIFI_DRIVER_NONE;
	}
	retry_at = INT64_MAX;
	start_connect(next, now);
	return ZF_WIFI_DRIVER_CONNECT;
}

/* Driver requests block for the whole association on AIROC, so they get a queue of their own. */
static struct k_work_q request_queue;
K_THREAD_STACK_DEFINE(request_stack, 4096);
static zf_wifi_driver_action_t request_action;
static zf_wifi_network_t request_network;
static uint32_t request_generation;

static void request_wakeup_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	zf_app_wakeup();
}

K_WORK_DEFINE(request_wakeup_work, request_wakeup_handler);

static void request_handler(struct k_work *work)
{
	zf_wifi_driver_action_t action = request_action;
	int err;

	ARG_UNUSED(work);
	err = zf_wifi_driver_request(action, iface, action == ZF_WIFI_DRIVER_CONNECT ? &request_network : NULL);
	if (action == ZF_WIFI_DRIVER_CONNECT) {
		memset(&request_network, 0, sizeof(request_network));
	}
	if (err != 0 && action != ZF_WIFI_DRIVER_VERIFY_UP && action != ZF_WIFI_DRIVER_VERIFY_DOWN) {
		LOG_ERR("Wi-Fi request %d failed: %d", action, err);
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	request_result = (struct request_result){
		.action = action, .generation = request_generation, .status = err,
	};
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
	/* Wake again after request_work becomes idle, so the poll loop can dispatch its follow-up. */
	if (k_work_submit_to_queue(&request_queue, &request_wakeup_work) < 0) {
		LOG_ERR("Wi-Fi request wakeup queue unavailable");
	}
}

K_WORK_DEFINE(request_work, request_handler);

void zf_wifi_poll(void)
{
	int64_t now = k_uptime_get();
	zf_wifi_driver_action_t action;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	apply_events(now);
	apply_request_result(now);
	if (atomic_cas(&scan_done_pending, 1, 0)) {
		finish_scan(atomic_get(&scan_done_status));
	}
	reconcile_event_overflow();
	apply_timeouts(now);
	if (k_work_busy_get(&request_work) != 0) {
		k_mutex_unlock(&wifi_lock);
		return;
	}
	/* Only the idle worker's buffer is available for the next connection snapshot. */
	action = iface != NULL ? next_action(now, &request_network) : ZF_WIFI_DRIVER_NONE;
	if (action != ZF_WIFI_DRIVER_NONE) {
		request_action = action;
		if (action == ZF_WIFI_DRIVER_CONNECT || action == ZF_WIFI_DRIVER_VERIFY_UP) {
			request_generation = connection_generation;
		} else if (action == ZF_WIFI_DRIVER_VERIFY_DOWN) {
			request_generation = disconnect_generation;
		} else if (action == ZF_WIFI_DRIVER_SCAN) {
			request_generation = scan_policy.generation;
		} else {
			request_generation = 0;
		}
		if (k_work_submit_to_queue(&request_queue, &request_work) < 0) {
			LOG_ERR("Wi-Fi request queue unavailable");
			if (action == ZF_WIFI_DRIVER_CONNECT) {
				memset(&request_network, 0, sizeof(request_network));
				link_down(now, ZF_WIRELESS_DETAIL_RADIO);
			} else if (action == ZF_WIFI_DRIVER_SCAN) {
				finish_scan(-EIO);
			} else if (action == ZF_WIFI_DRIVER_VERIFY_UP || action == ZF_WIFI_DRIVER_VERIFY_DOWN) {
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
	bool request_busy = k_work_busy_get(&request_work) != 0;

	if (!request_busy && saved_join_allowed()) {
		deadline = retry_at;
	}
	if (link != LINK_STOPPING || !request_busy) {
		deadline = MIN(deadline, link_deadline);
	}
	if (scan_policy.phase == SCAN_ACTIVE) {
		deadline = MIN(deadline, scan_policy.deadline_ms);
	}
	if (!request_busy) {
		deadline = MIN(deadline, link_verify_at);
	}
	k_mutex_unlock(&wifi_lock);
	return deadline;
}

void zf_wifi_init(bool enabled)
{
	zf_app_lock();
	k_mutex_lock(&wifi_lock, K_FOREVER);
	atomic_clear(&event_overflow_pending);
	atomic_clear(&scan_done_pending);
	atomic_clear(&interface_down_pending);
	saved_enabled = enabled;
	retry_blocked = false;
	iface = net_if_get_first_wifi();
	if (iface == NULL) {
		wifi_state = enabled ? ZF_WIFI_FAILED : ZF_WIFI_OFF;
		saved_detail = enabled ? ZF_WIRELESS_DETAIL_RADIO : ZF_WIRELESS_DETAIL_NONE;
		k_mutex_unlock(&wifi_lock);
		zf_app_unlock();
		LOG_ERR("Wi-Fi interface unavailable");
		return;
	}
	zf_wifi_driver_listen(iface, driver_event, driver_scan_result);
	resume_saved_network(k_uptime_get());
	k_mutex_unlock(&wifi_lock);
	zf_app_unlock();
	k_work_queue_start(&request_queue, request_stack, K_THREAD_STACK_SIZEOF(request_stack), 5, NULL);
}

bool zf_wifi_test_active(void)
{
	bool active;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	active = test_state == ZF_WIFI_TESTING;
	k_mutex_unlock(&wifi_lock);
	return active;
}

bool zf_wifi_test_joined(void)
{
	bool joined;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	joined = test_state == ZF_WIFI_TEST_JOINED;
	k_mutex_unlock(&wifi_lock);
	return joined;
}

bool zf_wifi_scan_active(void)
{
	bool active;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	active = scan_driver_busy();
	k_mutex_unlock(&wifi_lock);
	return active;
}

int zf_wifi_connect(void)
{
	zf_wifi_network_t network = {0};
	int err;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (radio_busy()) {
		err = -EBUSY;
		goto out;
	}
	err = read_network(&network);
	if (err) {
		if (err == -EBUSY) {
			err = -EAGAIN;
		}
		goto out;
	}
	if (++test_generation == 0) {
		++test_generation;
	}
	test = network;
	if (iface == NULL) {
		test_state = ZF_WIFI_TEST_FAILED;
		join_detail = ZF_WIRELESS_DETAIL_RADIO;
		memset(test.password, 0, sizeof(test.password));
		err = -ENODEV;
		goto out;
	}
	if (owner == ZF_WIFI_OWNER_TEST) {
		release_link();
	}
	test_state = ZF_WIFI_TESTING;
	join_detail = ZF_WIRELESS_DETAIL_NONE;
	retry_at = INT64_MAX;
out:
	k_mutex_unlock(&wifi_lock);
	for (volatile char *byte = network.password; byte < network.password + sizeof(network.password); ++byte) {
		*byte = 0;
	}
	if (!err) {
		zf_app_wakeup();
	}
	return err;
}

void zf_wifi_test_cancel(void)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	test_state = ZF_WIFI_OFF;
	memset(&test, 0, sizeof(test));
	if (owner != ZF_WIFI_OWNER_SAVED) {
		release_link();
		resume_saved_network(k_uptime_get());
	}
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
}

int zf_wifi_scan_start(void)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (iface == NULL) {
		k_mutex_unlock(&wifi_lock);
		return -ENODEV;
	}
	if (radio_busy()) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (++scan_policy.generation == 0) {
		++scan_policy.generation;
	}
	scan_policy.phase = SCAN_QUEUED;
	memset(&scan, 0, sizeof(scan));
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
	return 0;
}

int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length, int8_t *rssi,
		       uint8_t *security)
{
	const zf_wifi_scan_entry_t *entry;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_driver_busy()) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (scan_policy.phase != SCAN_COMPLETE || generation != scan_policy.generation) {
		k_mutex_unlock(&wifi_lock);
		return -ESTALE;
	}
	if (index >= scan.count) {
		k_mutex_unlock(&wifi_lock);
		return -EINVAL;
	}
	entry = &scan.entries[index];
	memcpy(ssid, entry->ssid, ZF_SSID_MAX_BYTES);
	*ssid_length = entry->ssid_length;
	*rssi = entry->rssi;
	*security = entry->security;
	k_mutex_unlock(&wifi_lock);
	return 0;
}

static void ipv4_address(uint8_t out[4])
{
	const struct in_addr *address = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);

	if (address != NULL) {
		memcpy(out, address->s4_addr, 4);
	}
}

int zf_wifi_status(zf_wireless_t *status)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);

	if (err) {
		return err;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	const uint8_t *shown_ssid = test.ssid_length ? test.ssid : ssid;
	uint8_t shown_length = test.ssid_length ? test.ssid_length : ssid_length;

	if (test_state != ZF_WIFI_OFF) {
		status->wifi_state = test_state;
		status->detail = test_state == ZF_WIFI_TEST_FAILED ? join_detail : ZF_WIRELESS_DETAIL_NONE;
	} else {
		status->wifi_state = wifi_state;
		if (saved_detail != ZF_WIRELESS_DETAIL_NONE) {
			status->detail = saved_detail;
		}
	}
	if (link == LINK_UP && iface != NULL) {
		ipv4_address(status->ipv4);
	}
	status->ssid_length = shown_length;
	if (shown_length) {
		memcpy(status->ssid, shown_ssid, shown_length);
	}
	switch (scan_policy.phase) {
	case SCAN_IDLE:
		status->scan_state = ZF_SCAN_IDLE;
		break;
	case SCAN_QUEUED:
	case SCAN_ACTIVE:
		status->scan_state = ZF_SCAN_RUNNING;
		break;
	case SCAN_COMPLETE:
		status->scan_state = ZF_SCAN_COMPLETE;
		break;
	case SCAN_QUARANTINED:
	case SCAN_FAILED:
		status->scan_state = ZF_SCAN_FAILED;
		break;
	}
	status->scan_generation = scan_policy.generation;
	status->scan_count = scan_policy.phase == SCAN_COMPLETE ? scan.count : 0;
	status->test_generation = test_generation;
	bool configured = ssid_length != 0;

	k_mutex_unlock(&wifi_lock);
	return configured;
}

#else

void zf_wifi_init(bool enabled)
{
	(void)enabled;
}

void zf_wifi_poll(void)
{
}

int64_t zf_wifi_next_deadline(void)
{
	return INT64_MAX;
}

bool zf_wifi_test_active(void)
{
	return false;
}

bool zf_wifi_test_joined(void)
{
	return false;
}

bool zf_wifi_scan_active(void)
{
	return false;
}

int zf_wifi_connect(void)
{
	return -ENOTSUP;
}

void zf_wifi_test_cancel(void)
{
}

int zf_wifi_scan_start(void)
{
	return -ENOTSUP;
}

int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length,
		       int8_t *rssi, uint8_t *security)
{
	(void)generation;
	(void)index;
	(void)ssid;
	(void)ssid_length;
	(void)rssi;
	(void)security;
	return -ENOTSUP;
}

int zf_wifi_status(zf_wireless_t *status)
{
	int err = zf_settings_read_wifi(status->ssid, &status->ssid_length, NULL, NULL);

	return err ? err : status->ssid_length != 0;
}

#endif
