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
/* retry_at value while no saved-network retry is armed. */
#define RETRY_NONE INT64_MAX

/** Link-machine state of the managed Wi-Fi interface. */
enum link {
	LINK_DOWN, /**< Associated with nothing. */
	LINK_CONNECTING, /**< A connect request is outstanding. */
	LINK_UP, /**< Joined, address pending or bound. */
	LINK_LEAVING, /**< A disconnect is outstanding. */
};

/** Profile currently owning the managed link. */
enum owner {
	ZF_WIFI_OWNER_NONE, /**< No operation owns the link. */
	ZF_WIFI_OWNER_SAVED, /**< Saved-network join or connection. */
	ZF_WIFI_OWNER_TEST, /**< Candidate join or connection. */
};

/** Candidate command phase, retained until replaced or canceled. */
enum command {
	ZF_WIFI_COMMAND_IDLE, /**< No candidate command result is active. */
	ZF_WIFI_COMMAND_QUEUED, /**< Waiting for the interface to be released. */
	ZF_WIFI_COMMAND_TESTING, /**< Candidate join is in progress. */
	ZF_WIFI_COMMAND_JOINED, /**< Candidate join succeeded. */
	ZF_WIFI_COMMAND_FAILED, /**< Candidate join failed. */
};

/** Deferred follow-up for the managed link, separate from an executing driver request. */
enum link_work {
	ZF_WIFI_LINK_WORK_IDLE, /**< No deferred link operation. */
	ZF_WIFI_LINK_WORK_LEAVE, /**< Disconnect should be issued or retried. */
	ZF_WIFI_LINK_WORK_VERIFY_UP, /**< Connection should be verified. */
	ZF_WIFI_LINK_WORK_VERIFY_DOWN, /**< Disconnection should be verified. */
};

/** Scan driver ownership, independent of the host-visible result. */
enum scan_driver {
	ZF_WIFI_SCAN_DRIVER_IDLE, /**< No scan owns the driver. */
	ZF_WIFI_SCAN_DRIVER_PENDING, /**< Scan admitted but not dispatched. */
	ZF_WIFI_SCAN_DRIVER_ACTIVE, /**< Scan dispatched to the driver. */
	ZF_WIFI_SCAN_DRIVER_QUARANTINED, /**< Timed out locally; awaiting driver completion. */
};

/** Event-queue messages consumed by the poll loop. */
enum event {
	EVENT_UP, /**< Link established, as normalized by the driver adapter; verification follows. */
	EVENT_DOWN_CONNECTED, /**< Link lost after a successful join. */
	EVENT_DOWN_CONNECTING, /**< A connect attempt failed or was dropped. */
	EVENT_DISCONNECT_FAILED, /**< A requested disconnect did not complete. */
};

K_MSGQ_DEFINE(events, sizeof(enum event), 16, 4);
static atomic_t event_overflow_pending = ATOMIC_INIT(0);
static atomic_t scan_done_pending = ATOMIC_INIT(0);
static atomic_t scan_done_status;
static atomic_t interface_down_pending;

static struct net_if *iface;

/** Completion of the single outstanding driver request, protected by wifi_lock. */
struct request_result {
	zf_wifi_driver_action_t action; /**< Operation that finished. */
	uint32_t generation; /**< Connection, disconnect verification or scan generation. */
	int status; /**< Driver request result. */
	bool pending; /**< The poll loop has not consumed this result. */
};

/* Poll consumes the result before dispatching another request, so one slot cannot be overwritten. */
static struct request_result request_result;

static bool saved_enabled;
static uint8_t wifi_state;
static uint8_t saved_detail;
static int64_t retry_at = RETRY_NONE;
static int64_t retry_delay = RETRY_DELAY_MS;

static enum link link;
static enum owner owner;
static bool connect_quarantined;
static int64_t connect_deadline;
static int64_t leave_deadline;
static uint32_t connection_generation;
static uint32_t disconnect_generation;
static enum link_work link_work;
static int64_t link_verify_at;
static bool interface_cleanup_pending;

static enum command command;
static uint8_t join_detail;
static zf_wifi_network_t test;
static uint8_t test_generation;

/** Scan lifecycle; wifi_lock protects both lifecycle and result table. */
static struct {
	enum scan_driver driver; /**< Driver ownership phase. */
	int64_t deadline_ms; /**< Active scan deadline in monotonic milliseconds. */
	uint16_t generation; /**< Nonzero generation of the last admitted scan. */
	uint8_t state; /**< Host-visible ZF_SCAN_* state. */
} scan_policy;
static zf_wifi_scan_table_t scan;

/*
 * Link and owner track the observed station; link_work records its deferred follow-up. Scan state is host-visible,
 * while scan driver ownership prevents a timed-out scan from overlapping a later driver operation.
 */

static bool scan_driver_busy(void)
{
	return scan_policy.driver != ZF_WIFI_SCAN_DRIVER_IDLE;
}

static void schedule_retry(int64_t now)
{
	retry_at = now + retry_delay;
	retry_delay = MIN(retry_delay * 2, RETRY_MAX_MS);
}

/* Drop the current link; its disconnect event is then ignored as an expected leave. */
static void release_link(void)
{
	owner = ZF_WIFI_OWNER_NONE;
	if (link_work == ZF_WIFI_LINK_WORK_VERIFY_UP) {
		link_work = ZF_WIFI_LINK_WORK_IDLE;
	}
	if (link != LINK_DOWN && link != LINK_LEAVING) {
		link_work = ZF_WIFI_LINK_WORK_LEAVE;
	}
}

static void fail_test(uint8_t detail, int64_t now)
{
	if (link != LINK_DOWN) {
		connect_quarantined = true;
		if (link != LINK_LEAVING) {
			leave_deadline = 0;
		}
	}
	command = ZF_WIFI_COMMAND_FAILED;
	join_detail = detail;
	memset(test.password, 0, sizeof(test.password));
	release_link();
	retry_delay = RETRY_DELAY_MS;
	retry_at = now;
	wifi_state = saved_enabled ? ZF_WIFI_CONNECTING : ZF_WIFI_OFF;
	LOG_WRN("Wi-Fi test failed (detail %u)", detail);
}

static void saved_failed(uint8_t detail, int64_t now)
{
	owner = ZF_WIFI_OWNER_NONE;
	wifi_state = ZF_WIFI_FAILED;
	saved_detail = detail;
	schedule_retry(now);
}

static void link_up(void)
{
	link = LINK_UP;
	if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING) {
		command = ZF_WIFI_COMMAND_JOINED;
		join_detail = ZF_WIRELESS_DETAIL_NONE;
		LOG_INF("Wi-Fi test joined");
	} else if (owner == ZF_WIFI_OWNER_SAVED) {
		wifi_state = ZF_WIFI_CONNECTED;
		saved_detail = ZF_WIRELESS_DETAIL_NONE;
		retry_delay = RETRY_DELAY_MS;
		LOG_INF("Wi-Fi connected");
	} else {
		link_work = ZF_WIFI_LINK_WORK_LEAVE;
	}
}

static void link_down(int64_t now)
{
	enum link previous = link;

	link = LINK_DOWN;
	if (previous == LINK_LEAVING) {
		connect_quarantined = false;
		link_work = ZF_WIFI_LINK_WORK_IDLE;
	}
	if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING) {
		fail_test(ZF_WIRELESS_DETAIL_NONE, now);
	} else if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_JOINED) {
		owner = ZF_WIFI_OWNER_NONE;
		command = ZF_WIFI_COMMAND_FAILED;
		join_detail = ZF_WIRELESS_DETAIL_LINK_LOST;
		wifi_state = saved_enabled ? ZF_WIFI_FAILED : ZF_WIFI_OFF;
		schedule_retry(now);
		LOG_WRN("Test Wi-Fi link lost");
	} else if (owner == ZF_WIFI_OWNER_SAVED) {
		saved_failed(ZF_WIRELESS_DETAIL_NONE, now);
		LOG_WRN("Wi-Fi link down");
	} else {
		owner = ZF_WIFI_OWNER_NONE;
	}
}

static void finish_scan(int status)
{
	if (scan_policy.driver != ZF_WIFI_SCAN_DRIVER_ACTIVE &&
	    scan_policy.driver != ZF_WIFI_SCAN_DRIVER_QUARANTINED) {
		return;
	}
	scan_policy.driver = ZF_WIFI_SCAN_DRIVER_IDLE;
	if (scan_policy.state != ZF_SCAN_RUNNING) {
		return;
	}
	scan_policy.state = status == 0 ? ZF_SCAN_COMPLETE : ZF_SCAN_FAILED;
	if (status != 0) {
		scan.count = 0;
		LOG_WRN("Wi-Fi scan failed: %d", status);
		return;
	}
	zf_wifi_scan_table_sort(&scan);
}

static void post(enum event event)
{
	if (k_msgq_put(&events, &event, K_NO_WAIT) != 0) {
		atomic_set(&event_overflow_pending, 1);
		LOG_ERR("Wi-Fi event queue full");
	}
	zf_app_wakeup();
}

static void post_scan_done(int status)
{
	atomic_set(&scan_done_status, status);
	atomic_set(&scan_done_pending, 1);
	zf_app_wakeup();
}

static void driver_event(zf_wifi_driver_event_t event, int status)
{
	switch (event) {
	case ZF_WIFI_DRIVER_EVENT_UP:
		post(EVENT_UP);
		break;
	case ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED:
		post(EVENT_DOWN_CONNECTING);
		break;
	case ZF_WIFI_DRIVER_EVENT_DISCONNECTED:
		post(EVENT_DOWN_CONNECTED);
		break;
	case ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED:
		post(EVENT_DISCONNECT_FAILED);
		break;
	case ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN:
		atomic_set(&interface_down_pending, 1);
		zf_app_wakeup();
		break;
	case ZF_WIFI_DRIVER_EVENT_SCAN_DONE:
		post_scan_done(status);
		break;
	}
}

static void driver_scan_result(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_policy.state == ZF_SCAN_RUNNING && scan_policy.driver == ZF_WIFI_SCAN_DRIVER_ACTIVE) {
		zf_wifi_scan_table_add(&scan, ssid, ssid_length, rssi, security);
	}
	k_mutex_unlock(&wifi_lock);
}

static void apply_events(int64_t now)
{
	enum event event;

	while (k_msgq_get(&events, &event, K_NO_WAIT) == 0) {
		switch (event) {
		case EVENT_UP:
			if (link == LINK_CONNECTING && owner != ZF_WIFI_OWNER_NONE) {
				link_work = ZF_WIFI_LINK_WORK_VERIFY_UP;
				link_verify_at = 0;
			}
			break;
		case EVENT_DOWN_CONNECTED:
			if (link == LINK_LEAVING && interface_cleanup_pending) {
				interface_cleanup_pending = false;
			}
			link_down(now);
			break;
		case EVENT_DOWN_CONNECTING:
			if (link == LINK_LEAVING) {
				break;
			} else if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING) {
				fail_test(ZF_WIRELESS_DETAIL_NONE, now);
			} else {
				link_down(now);
			}
			break;
		case EVENT_DISCONNECT_FAILED:
			link_work = ZF_WIFI_LINK_WORK_VERIFY_DOWN;
			if (link != LINK_LEAVING) {
				link = LINK_LEAVING;
			}
			leave_deadline = now + LEAVE_TIMEOUT_MS;
			break;
		default:
			break;
		}
	}
	if (atomic_clear(&interface_down_pending) != 0 &&
	    (link == LINK_UP || link == LINK_CONNECTING)) {
		link = LINK_LEAVING;
		link_work = ZF_WIFI_LINK_WORK_LEAVE;
		connect_quarantined = true;
		leave_deadline = now;
		interface_cleanup_pending = true;
	}
}

static void apply_request_result(int64_t now)
{
	struct request_result result = request_result;

	if (!result.pending) {
		return;
	}
	request_result.pending = false;
	switch (result.action) {
	case ZF_WIFI_DRIVER_VERIFY_UP:
		if (result.generation == connection_generation && owner != ZF_WIFI_OWNER_NONE) {
			if (result.status == 0 && link == LINK_CONNECTING) {
				link_work = ZF_WIFI_LINK_WORK_IDLE;
				link_up();
			} else if (result.status == ZF_WIFI_DRIVER_LINK_DOWN && link == LINK_UP) {
				link_work = ZF_WIFI_LINK_WORK_IDLE;
				link_down(now);
			} else if (result.status != 0 && (link == LINK_CONNECTING || link == LINK_UP)) {
				link_work = ZF_WIFI_LINK_WORK_VERIFY_UP;
				link_verify_at = now + VERIFY_RETRY_MS;
			}
		}
		break;
	case ZF_WIFI_DRIVER_VERIFY_DOWN:
		if (result.generation == disconnect_generation && link == LINK_LEAVING) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
			if (result.status == 0 && !interface_cleanup_pending) {
				link_down(now);
			} else {
				link_work = ZF_WIFI_LINK_WORK_LEAVE;
				leave_deadline = now + LEAVE_TIMEOUT_MS;
				if (result.status != 0) {
					LOG_WRN("Wi-Fi disconnect state is uncertain; retrying");
				}
			}
		}
		break;
	case ZF_WIFI_DRIVER_DISCONNECT:
		if (result.status != 0 && link == LINK_LEAVING) {
			link_work = ZF_WIFI_LINK_WORK_VERIFY_DOWN;
			leave_deadline = now + LEAVE_TIMEOUT_MS;
		}
		break;
	case ZF_WIFI_DRIVER_CONNECT:
		if (result.status != 0 && result.generation == connection_generation &&
		    link == LINK_CONNECTING && owner != ZF_WIFI_OWNER_NONE) {
			link = LINK_DOWN;
			if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING) {
				fail_test(ZF_WIRELESS_DETAIL_TIMEOUT, now);
			} else if (owner == ZF_WIFI_OWNER_SAVED) {
				saved_failed(ZF_WIRELESS_DETAIL_NONE, now);
			}
		}
		break;
	case ZF_WIFI_DRIVER_SCAN:
		if (result.status != 0 && result.generation == scan_policy.generation &&
		    scan_policy.driver == ZF_WIFI_SCAN_DRIVER_ACTIVE && scan_policy.state == ZF_SCAN_RUNNING) {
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
	if (link == LINK_LEAVING) {
		if (interface_cleanup_pending) {
			return;
		}
		link_work = ZF_WIFI_LINK_WORK_VERIFY_DOWN;
	} else if (link == LINK_CONNECTING || link == LINK_UP) {
		link_work = ZF_WIFI_LINK_WORK_VERIFY_UP;
		link_verify_at = 0;
	}
}

static void apply_timeouts(int64_t now)
{
	if (link == LINK_LEAVING && link_work != ZF_WIFI_LINK_WORK_LEAVE &&
	    now >= leave_deadline) {
		LOG_WRN("Wi-Fi disconnect not confirmed; checking interface state");
		link_work = ZF_WIFI_LINK_WORK_VERIFY_DOWN;
		leave_deadline = now + LEAVE_TIMEOUT_MS;
	}
	if (link == LINK_CONNECTING && now >= connect_deadline) {
		if (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING) {
			fail_test(ZF_WIRELESS_DETAIL_TIMEOUT, now);
		} else if (owner == ZF_WIFI_OWNER_SAVED) {
			saved_failed(ZF_WIRELESS_DETAIL_TIMEOUT, now);
			link_work = ZF_WIFI_LINK_WORK_LEAVE;
			LOG_WRN("Wi-Fi connect timed out");
		}
	}
	if (scan_policy.state == ZF_SCAN_RUNNING && scan_policy.driver == ZF_WIFI_SCAN_DRIVER_ACTIVE &&
	    now >= scan_policy.deadline_ms) {
		scan_policy.state = ZF_SCAN_FAILED;
		scan_policy.driver = ZF_WIFI_SCAN_DRIVER_QUARANTINED;
		scan.count = 0;
		LOG_ERR("Wi-Fi scan timed out; driver remains quarantined until completion or reboot");
	}
}

static void start_connect(enum owner next, int64_t now)
{
	if (++connection_generation == 0) {
		++connection_generation;
	}
	owner = next;
	link = LINK_CONNECTING;
	connect_deadline = now + CONNECT_TIMEOUT_MS;
}

/** Whether lifecycle ownership permits a saved-network attempt, independent of its retry timer. */
static bool saved_join_allowed(void)
{
	return saved_enabled && iface != NULL && owner == ZF_WIFI_OWNER_NONE && link == LINK_DOWN &&
	       !connect_quarantined && link_work != ZF_WIFI_LINK_WORK_VERIFY_UP &&
	       (command == ZF_WIFI_COMMAND_IDLE || command == ZF_WIFI_COMMAND_FAILED) && !scan_driver_busy();
}

static zf_wifi_driver_action_t next_action(int64_t now, zf_wifi_network_t *network)
{
	if (link == LINK_LEAVING) {
		if (link_work == ZF_WIFI_LINK_WORK_VERIFY_DOWN) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
			if (++disconnect_generation == 0) {
				++disconnect_generation;
			}
			return ZF_WIFI_DRIVER_VERIFY_DOWN;
		}
		if (link_work == ZF_WIFI_LINK_WORK_LEAVE && now >= leave_deadline) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
			leave_deadline = now + LEAVE_TIMEOUT_MS;
			return ZF_WIFI_DRIVER_DISCONNECT;
		}
		return ZF_WIFI_DRIVER_NONE;
	}
	if (link_work == ZF_WIFI_LINK_WORK_LEAVE) {
		if (link != LINK_DOWN) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
			link = LINK_LEAVING;
			leave_deadline = now + LEAVE_TIMEOUT_MS;
			return ZF_WIFI_DRIVER_DISCONNECT;
		}
		if (!connect_quarantined) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
		}
	}
	if (connect_quarantined) {
		if (now < leave_deadline) {
			return ZF_WIFI_DRIVER_NONE;
		}
		if (link_work != ZF_WIFI_LINK_WORK_LEAVE) {
			link_work = ZF_WIFI_LINK_WORK_IDLE;
		}
		link = LINK_LEAVING;
		leave_deadline = now + LEAVE_TIMEOUT_MS;
		return ZF_WIFI_DRIVER_DISCONNECT;
	}
	if (link_work == ZF_WIFI_LINK_WORK_VERIFY_UP) {
		if (now < link_verify_at) {
			return ZF_WIFI_DRIVER_NONE;
		}
		link_work = ZF_WIFI_LINK_WORK_IDLE;
		return ZF_WIFI_DRIVER_VERIFY_UP;
	}
	if (scan_policy.driver == ZF_WIFI_SCAN_DRIVER_PENDING) {
		if (link == LINK_CONNECTING && owner == ZF_WIFI_OWNER_SAVED) {
			/* A join in progress blocks scanning; resume the saved network once the scan ends. */
			owner = ZF_WIFI_OWNER_NONE;
			retry_at = now;
			link = LINK_LEAVING;
			leave_deadline = now + LEAVE_TIMEOUT_MS;
			return ZF_WIFI_DRIVER_DISCONNECT;
		}
		scan_policy.driver = ZF_WIFI_SCAN_DRIVER_ACTIVE;
		scan_policy.deadline_ms = now + ZF_WIFI_DRIVER_SCAN_TIMEOUT_MS;
		return ZF_WIFI_DRIVER_SCAN;
	}
	if (command == ZF_WIFI_COMMAND_QUEUED) {
		if (link != LINK_DOWN) {
			owner = ZF_WIFI_OWNER_NONE;
			if (link_work == ZF_WIFI_LINK_WORK_VERIFY_UP) {
				link_work = ZF_WIFI_LINK_WORK_IDLE;
			}
			link = LINK_LEAVING;
			leave_deadline = now + LEAVE_TIMEOUT_MS;
			return ZF_WIFI_DRIVER_DISCONNECT;
		}
		start_connect(ZF_WIFI_OWNER_TEST, now);
		command = ZF_WIFI_COMMAND_TESTING;
		*network = test;
		return ZF_WIFI_DRIVER_CONNECT;
	}
	if (saved_join_allowed() && now >= retry_at) {
		int err = retry_blocked ? -EBUSY :
			zf_settings_read_wifi(network->ssid, &network->ssid_length, network->password, NULL);

		if (err || network->ssid_length == 0) {
			wifi_state = err ? ZF_WIFI_CONNECTING : ZF_WIFI_OFF;
			retry_at = now + RETRY_DELAY_MS;
			return ZF_WIFI_DRIVER_NONE;
		}
		retry_at = RETRY_NONE;
		wifi_state = ZF_WIFI_CONNECTING;
		start_connect(ZF_WIFI_OWNER_SAVED, now);
		return ZF_WIFI_DRIVER_CONNECT;
	}
	return ZF_WIFI_DRIVER_NONE;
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

static void perform_request(zf_wifi_driver_action_t action, zf_wifi_network_t *network, uint32_t generation)
{
	int err = zf_wifi_driver_request(action, iface, action == ZF_WIFI_DRIVER_CONNECT ? network : NULL);

	if (action == ZF_WIFI_DRIVER_CONNECT) {
		memset(network, 0, sizeof(*network));
	}
	if (err != 0 && action != ZF_WIFI_DRIVER_VERIFY_UP && action != ZF_WIFI_DRIVER_VERIFY_DOWN) {
		LOG_ERR("Wi-Fi request %d failed: %d", action, err);
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	request_result = (struct request_result){
		.action = action, .generation = generation, .status = err, .pending = true,
	};
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
}

static void request_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	perform_request(request_action, &request_network, request_generation);
	if (k_work_submit_to_queue(&request_queue, &request_wakeup_work) < 0) {
		LOG_ERR("Wi-Fi request wakeup queue unavailable");
	}
}

K_WORK_DEFINE(request_work, request_handler);

void zf_wifi_poll(void)
{
	int64_t now = k_uptime_get();
	zf_wifi_network_t network = {0};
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
	action = iface != NULL ? next_action(now, &network) : ZF_WIFI_DRIVER_NONE;
	if (action != ZF_WIFI_DRIVER_NONE) {
		request_action = action;
		if (action == ZF_WIFI_DRIVER_CONNECT) {
			request_network = network;
			request_generation = connection_generation;
			memset(&network, 0, sizeof(network));
		} else if (action == ZF_WIFI_DRIVER_VERIFY_UP) {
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
				link = LINK_DOWN;
				if (owner == ZF_WIFI_OWNER_TEST) {
					fail_test(ZF_WIRELESS_DETAIL_RADIO, now);
				} else {
					saved_failed(ZF_WIRELESS_DETAIL_RADIO, now);
				}
			} else if (action == ZF_WIFI_DRIVER_SCAN) {
				finish_scan(-EIO);
			} else if (action == ZF_WIFI_DRIVER_VERIFY_UP) {
				link_work = ZF_WIFI_LINK_WORK_VERIFY_UP;
				link_verify_at = now;
			} else if (action == ZF_WIFI_DRIVER_VERIFY_DOWN) {
				link_work = ZF_WIFI_LINK_WORK_VERIFY_DOWN;
			} else {
				link_work = ZF_WIFI_LINK_WORK_LEAVE;
			}
		}
	}
	k_mutex_unlock(&wifi_lock);
	for (volatile char *byte = network.password; byte < network.password + sizeof(network.password); ++byte) {
		*byte = 0;
	}
	memset(&network, 0, sizeof(network));
}

int64_t zf_wifi_next_deadline(void)
{
	int64_t deadline = INT64_MAX;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	bool request_busy = k_work_busy_get(&request_work) != 0;

	if (!request_busy && saved_join_allowed()) {
		deadline = retry_at;
	}
	if (link == LINK_CONNECTING &&
	    (owner == ZF_WIFI_OWNER_SAVED ||
	     (owner == ZF_WIFI_OWNER_TEST && command == ZF_WIFI_COMMAND_TESTING))) {
		deadline = MIN(deadline, connect_deadline);
	}
	if (link == LINK_LEAVING && (link_work != ZF_WIFI_LINK_WORK_LEAVE || !request_busy)) {
		deadline = MIN(deadline, leave_deadline);
	}
	if (scan_policy.state == ZF_SCAN_RUNNING && scan_policy.driver == ZF_WIFI_SCAN_DRIVER_ACTIVE) {
		deadline = MIN(deadline, scan_policy.deadline_ms);
	}
	if (!request_busy && link != LINK_LEAVING) {
		if (connect_quarantined) {
			deadline = MIN(deadline, leave_deadline);
		} else if (link_work == ZF_WIFI_LINK_WORK_VERIFY_UP) {
			deadline = MIN(deadline, link_verify_at);
		}
	}
	k_mutex_unlock(&wifi_lock);
	return deadline;
}

void zf_wifi_init(bool enabled)
{
	uint8_t ssid_length;
	int err = zf_settings_read_wifi(NULL, &ssid_length, NULL, NULL);

	zf_app_lock();
	k_mutex_lock(&wifi_lock, K_FOREVER);
	atomic_clear(&event_overflow_pending);
	atomic_clear(&scan_done_pending);
	atomic_clear(&interface_down_pending);
	saved_enabled = enabled;
	retry_blocked = false;
	iface = net_if_get_first_wifi();
	if (err || iface == NULL) {
		wifi_state = enabled ? ZF_WIFI_FAILED : ZF_WIFI_OFF;
		saved_detail = enabled ? ZF_WIRELESS_DETAIL_RADIO : ZF_WIRELESS_DETAIL_NONE;
		k_mutex_unlock(&wifi_lock);
		zf_app_unlock();
		LOG_ERR("Wi-Fi initialization unavailable: settings %d, interface %p", err, iface);
		return;
	}
	zf_wifi_driver_listen(iface, driver_event, driver_scan_result);
	if (saved_enabled && ssid_length != 0) {
		wifi_state = ZF_WIFI_CONNECTING;
		retry_at = k_uptime_get();
	} else if (saved_enabled) {
		retry_at = k_uptime_get() + RETRY_DELAY_MS;
	}
	k_mutex_unlock(&wifi_lock);
	zf_app_unlock();
	k_work_queue_start(&request_queue, request_stack, K_THREAD_STACK_SIZEOF(request_stack), 5, NULL);
}

bool zf_wifi_test_active(void)
{
	bool active;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	active = command == ZF_WIFI_COMMAND_QUEUED || command == ZF_WIFI_COMMAND_TESTING;
	k_mutex_unlock(&wifi_lock);
	return active;
}

bool zf_wifi_test_joined(void)
{
	bool joined;

	k_mutex_lock(&wifi_lock, K_FOREVER);
	joined = command == ZF_WIFI_COMMAND_JOINED;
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

int zf_wifi_test_start(const uint8_t *ssid, uint8_t ssid_length, const char *password)
{
	size_t password_length = 0;

	if (!ssid || !ssid_length || ssid_length > ZF_SSID_MAX_BYTES || !password) {
		return -EINVAL;
	}
	while (password_length < ZF_WIFI_PASSWORD_SIZE && password[password_length]) {
		++password_length;
	}
	if (password_length > ZF_WIFI_PASSWORD_MAX || (password_length && password_length < 8)) {
		return -EINVAL;
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (scan_driver_busy() || connect_quarantined) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (++test_generation == 0) {
		++test_generation;
	}
	memset(&test, 0, sizeof(test));
	memcpy(test.ssid, ssid, ssid_length);
	test.ssid_length = ssid_length;
	memcpy(test.password, password, password_length);
	if (iface == NULL) {
		command = ZF_WIFI_COMMAND_FAILED;
		join_detail = ZF_WIRELESS_DETAIL_RADIO;
		memset(test.password, 0, sizeof(test.password));
		k_mutex_unlock(&wifi_lock);
		return -ENODEV;
	}
	command = ZF_WIFI_COMMAND_QUEUED;
	join_detail = ZF_WIRELESS_DETAIL_NONE;
	retry_at = RETRY_NONE;
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
	return 0;
}

void zf_wifi_test_cancel(void)
{
	k_mutex_lock(&wifi_lock, K_FOREVER);
	if (owner == ZF_WIFI_OWNER_TEST && link != LINK_DOWN) {
		connect_quarantined = true;
		if (link != LINK_LEAVING) {
			leave_deadline = 0;
		}
	}
	command = ZF_WIFI_COMMAND_IDLE;
	memset(&test, 0, sizeof(test));
	if (owner == ZF_WIFI_OWNER_TEST || (owner == ZF_WIFI_OWNER_NONE && link != LINK_DOWN)) {
		release_link();
	}
	if (owner == ZF_WIFI_OWNER_NONE) {
		wifi_state = saved_enabled ? ZF_WIFI_CONNECTING : ZF_WIFI_OFF;
		retry_delay = RETRY_DELAY_MS;
		retry_at = saved_enabled ? k_uptime_get() : RETRY_NONE;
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
	if (connect_quarantined || scan_driver_busy()) {
		k_mutex_unlock(&wifi_lock);
		return -EBUSY;
	}
	if (++scan_policy.generation == 0) {
		++scan_policy.generation;
	}
	scan_policy.state = ZF_SCAN_RUNNING;
	scan_policy.driver = ZF_WIFI_SCAN_DRIVER_PENDING;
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
	if (scan_policy.state != ZF_SCAN_COMPLETE || generation != scan_policy.generation) {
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

	switch (command) {
	case ZF_WIFI_COMMAND_QUEUED:
	case ZF_WIFI_COMMAND_TESTING:
		status->wifi_state = ZF_WIFI_TESTING;
		status->detail = ZF_WIRELESS_DETAIL_NONE;
		break;
	case ZF_WIFI_COMMAND_JOINED:
		status->wifi_state = ZF_WIFI_TEST_JOINED;
		status->detail = ZF_WIRELESS_DETAIL_NONE;
		break;
	case ZF_WIFI_COMMAND_FAILED:
		status->wifi_state = ZF_WIFI_TEST_FAILED;
		status->detail = join_detail;
		break;
	default:
		status->wifi_state = wifi_state;
		if (saved_detail != ZF_WIRELESS_DETAIL_NONE) {
			status->detail = saved_detail;
		}
		break;
	}
	if (link == LINK_UP && iface != NULL) {
		ipv4_address(status->ipv4);
	}
	status->ssid_length = shown_length;
	if (shown_length) {
		memcpy(status->ssid, shown_ssid, shown_length);
	}
	status->scan_state = scan_policy.state;
	status->scan_generation = scan_policy.generation;
	status->scan_count = scan_policy.state == ZF_SCAN_COMPLETE ? scan.count : 0;
	status->test_generation = test_generation;
	bool configured = ssid_length != 0;

	k_mutex_unlock(&wifi_lock);
	return configured;
}

#else

int zf_wifi_status(zf_wireless_t *status)
{
	int err = zf_settings_read_wifi(status->ssid, &status->ssid_length, NULL, NULL);

	return err ? err : status->ssid_length != 0;
}

#endif
