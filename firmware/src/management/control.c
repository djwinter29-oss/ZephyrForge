#include "management/control.h"
#include "platform/board.h"
#include "app/capabilities.h"
#include "platform/led.h"
#include "platform/settings.h"
#include "benchmark/benchmark.h"
#include "storage/storage.h"
#include "wifi/wifi.h"
#include "app/runtime.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(zf_control, LOG_LEVEL_INF);

/* Flag bits are opcode-specific: reboot and MSC use bit 0 as confirm; save uses bits 0 and 1. */
#define FLAG_CONFIRM 0x01u
#define SAVE_FLAG_FORCED 0x01u
#define SAVE_FLAG_COMMIT 0x02u
#define ARGS_SIZE 64u
#define EDIT_SSID 0x01u
#define EDIT_PASSWORD 0x02u
#define EDIT_KEY 0x04u

/** Feature 20 result slot: the decoded result as replayed by GET_REPORT. */
typedef struct {
	uint8_t transaction_id; /**< Echoed request transaction. */
	uint8_t opcode; /**< Echoed request opcode. */
	uint8_t status; /**< ZF_STATUS_* outcome. */
	uint8_t error; /**< ZF_ERROR_* reason. */
	uint8_t data[63]; /**< Outcome detail and payload; data[0] is the wire detail byte. */
} result_t;

/** Normalized USB control request before execution. */
typedef struct {
	uint8_t transaction_id; /**< Nonzero request transaction echoed into the result. */
	uint8_t opcode; /**< Wire opcode, already range-checked by the dispatcher. */
	uint8_t flags; /**< Wire flags byte: confirm, forced-save and commit bits. */
	uint8_t args[64]; /**< Fixed 64-byte argument field: opcode-specific layout. */
} request_t;

static result_t usb_result;
static uint8_t edits;
static bool password_required;

/** Test validity belongs to the current editable Wi-Fi pair, not the retained link. */
static enum {
	PAIR_UNTESTED, /**< No applicable test result. */
	PAIR_TESTING, /**< The pending join can still validate this pair. */
	PAIR_TESTED, /**< This pair joined successfully. */
} pair_state;

/** Reset-class work that blocks later state-changing commands. */
typedef enum {
	PENDING_NONE, /**< No save or reboot outstanding. */
	PENDING_SAVE_USB, /**< USB-requested settings write in flight; its result goes to the USB slot. */
	PENDING_DISCARD_USB, /**< USB-requested settings reload in flight. */
	PENDING_REBOOT, /**< Reboot scheduled; only reads remain useful. */
} pending_t;

static pending_t pending;
static bool usb_save_result_unread;
static uint8_t save_commit_mask;
static struct k_work_q save_work_queue;
static bool save_queue_started;
K_THREAD_STACK_DEFINE(save_work_stack, 3072);

static void led(const request_t *request, result_t *result, int64_t now_ms);
static void reboot(const request_t *request, result_t *result, int64_t now_ms);
static void msc(const request_t *request, result_t *result, int64_t now_ms);
static void benchmark(const request_t *request, result_t *result, int64_t now_ms);
static void save(const request_t *request, result_t *result, int64_t now_ms);
static void stage_value(const request_t *request, result_t *result, int64_t now_ms);
static void test_wifi(const request_t *request, result_t *result, int64_t now_ms);
static void cancel_wifi_test(const request_t *request, result_t *result, int64_t now_ms);
static void start_wifi_scan(const request_t *request, result_t *result, int64_t now_ms);
static void scan_entry(const request_t *request, result_t *result, int64_t now_ms);

/** Per-opcode admission and framing; the handler validates only opcode-specific argument values. */
typedef struct {
	void (*handler)(const request_t *request, result_t *result, int64_t now_ms); /**< Opcode executor. */
	uint8_t capability; /**< ZF_CAP_* bit that must be built; zero marks an unassigned opcode. */
	uint8_t radio; /**< ZF_WIRELESS_* radio that must be built, or zero. */
	uint8_t flags; /**< Flag bits accepted before the handler runs; others are Malformed. */
	uint8_t args_used; /**< Leading argument bytes the handler reads; the rest must be zero. */
} opcode_policy_t;

/* Save and staging frame their own fields so their established error precedence is preserved. */
static const opcode_policy_t opcode_policy[ZF_OP_SCAN_ENTRY + 1] = {
	[ZF_OP_LED] = {led, ZF_CAP_LED, 0, 0, 1},
	[ZF_OP_REBOOT] = {reboot, ZF_CAP_REBOOT, 0, FLAG_CONFIRM, 0},
	[ZF_OP_MSC] = {msc, ZF_CAP_MSC, 0, FLAG_CONFIRM, 1},
	[ZF_OP_BENCHMARK] = {benchmark, ZF_CAP_BENCHMARK, 0, 0, 5},
	[ZF_OP_SAVE] = {save, ZF_CAP_SETTINGS, 0, 0xFFu, ARGS_SIZE},
	[ZF_OP_STAGE_SSID] = {stage_value, ZF_CAP_WIRELESS, ZF_WIRELESS_WIFI, 0, ARGS_SIZE},
	[ZF_OP_STAGE_PASSWORD] = {stage_value, ZF_CAP_WIRELESS, ZF_WIRELESS_WIFI, 0, ARGS_SIZE},
	[ZF_OP_STAGE_KEY] = {stage_value, ZF_CAP_WIRELESS, ZF_WIRELESS_BLE, 0, ARGS_SIZE},
	[ZF_OP_TEST_WIFI] = {test_wifi, ZF_CAP_WIRELESS, ZF_WIRELESS_WIFI, 0, 0},
	[ZF_OP_CANCEL_TEST] = {cancel_wifi_test, ZF_CAP_SETTINGS, 0, 0, 0},
	[ZF_OP_SCAN] = {start_wifi_scan, ZF_CAP_WIRELESS, ZF_WIRELESS_WIFI, 0, 0},
	[ZF_OP_SCAN_ENTRY] = {scan_entry, ZF_CAP_WIRELESS, ZF_WIRELESS_WIFI, 0, 3},
};

void zf_control_init(void)
{
	memset(&usb_result, 0, sizeof(usb_result));
	edits = 0;
	password_required = false;
	pair_state = PAIR_UNTESTED;
	pending = PENDING_NONE;
	usb_save_result_unread = false;
	save_commit_mask = 0;
}

static bool zero(const uint8_t *data, size_t size)
{
	while (size--) {
		if (*data++) {
			return false;
		}
	}
	return true;
}

static void finish(result_t *result, uint8_t status, uint8_t error, uint8_t detail)
{
	result->status = status;
	result->error = error;
	result->data[0] = detail;
}

/* A scheduled reset or an in-flight settings write blocks state-changing commands. */
static bool reject_if_reset_blocked(result_t *result)
{
	if (pending == PENDING_NONE) {
		return false;
	}
	finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY,
	       pending == PENDING_REBOOT ? ZF_DETAIL_REBOOT_PENDING : ZF_DETAIL_SAVE_PENDING);
	return true;
}

static bool reject_if_wifi_busy(result_t *result, bool scan_conflicts)
{
	if (zf_wifi_test_active()) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
		return true;
	}
	if (scan_conflicts && zf_wifi_scan_active()) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
		return true;
	}
	return false;
}

/** Keep feature admission in one descriptor table. */
static bool capable(const request_t *request)
{
	const opcode_policy_t *policy = &opcode_policy[request->opcode];

	return policy->capability != 0 && (ZF_CAPABILITIES & policy->capability) != 0 &&
	       (policy->radio == 0 || (ZF_RADIO_MASK & policy->radio) != 0);
}

/** Map a platform admission result: zero Completed, -EBUSY Busy, any other error Failed. */
static void finish_errno(result_t *result, int err)
{
	if (err == 0) {
		finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	} else if (err == -EBUSY) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
	} else {
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	}
}

static void reboot(const request_t *request, result_t *result, int64_t now_ms)
{
	(void)now_ms;
	if (!(request->flags & FLAG_CONFIRM)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	} else if (reject_if_reset_blocked(result)) {
		return;
	} else if (zf_storage_in_use()) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_CONFLICT);
	} else if (zf_board_schedule_reboot() != 0) {
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	} else {
		pending = PENDING_REBOOT;
		finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	}
}

static void save_complete(result_t *result, int err, uint8_t commit_mask, uint8_t stored_radios)
{
	int reboot_err = zf_board_schedule_reboot();

	if (err) {
		if (!reboot_err) {
			pending = PENDING_REBOOT;
		}
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED,
		       reboot_err ? 0 : ZF_DETAIL_SAVE_FAILED_REBOOT_SCHEDULED);
		return;
	}
	if (reboot_err) {
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, ZF_DETAIL_SAVED_REBOOT_FAILED);
		return;
	}
	pending = PENDING_REBOOT;
	finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	result->data[0] = 0;
	result->data[1] = 0;
	result->data[2] = 0;
	result->data[3] = stored_radios & ZF_RADIO_MASK;
	result->data[4] = commit_mask;
}

static void save_worker(struct k_work *work)
{
	int err = 0;
	bool discard;
	uint8_t ssid_length;
	uint8_t key_length;
	uint8_t stored_radios = 0;

	ARG_UNUSED(work);
	zf_app_lock();
	discard = pending == PENDING_DISCARD_USB;
	if (!discard) {
		/* The pending reservation excludes runtime credential edits and reloads through completion. */
		err = zf_settings_read_wifi(NULL, &ssid_length, NULL, NULL);
		if (!err) {
			err = zf_settings_read_ble_key(NULL, &key_length);
		}
		if (!err) {
			stored_radios = (ssid_length ? ZF_WIRELESS_WIFI : 0) | (key_length ? ZF_WIRELESS_BLE : 0);
		}
	}
	zf_app_unlock();
	if (discard) {
		err = zf_settings_load();
	} else if (!err) {
		err = zf_settings_save();
	}
	zf_app_lock();
	pending = PENDING_NONE;
	zf_wifi_settings_complete(err);
	if (err != -EBUSY) {
		edits = 0;
		password_required = false;
		pair_state = PAIR_UNTESTED;
	}
	if (discard) {
		finish(&usb_result, err ? ZF_STATUS_FAILED : ZF_STATUS_COMPLETED,
		       err ? ZF_ERROR_FAILED : ZF_ERROR_NONE, 0);
	} else {
		save_complete(&usb_result, err, save_commit_mask, stored_radios);
	}
	usb_save_result_unread = true;
	zf_app_unlock();
	zf_app_wakeup();
}

static K_WORK_DEFINE(save_work, save_worker);

static int submit_settings_work(void)
{
	if (!save_queue_started) {
		k_work_queue_start(&save_work_queue, save_work_stack, K_THREAD_STACK_SIZEOF(save_work_stack), 5, NULL);
		save_queue_started = true;
	}
	return k_work_submit_to_queue(&save_work_queue, &save_work);
}

static void save(const request_t *request, result_t *result, int64_t now_ms)
{
	uint8_t commit_mask = edits;
	int err;

	(void)now_ms;
	if (request->flags & SAVE_FLAG_FORCED) {
		finish(result, ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
		return;
	}
	if ((request->flags & ~SAVE_FLAG_COMMIT) || !zero(request->args + 4, ARGS_SIZE - 4)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
		return;
	}
	if (!zero(request->args, 4)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
		return;
	}
	if (reject_if_reset_blocked(result)) {
		return;
	}
	if (zf_storage_in_use()) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_CONFLICT);
		return;
	}
	if (edits && reject_if_wifi_busy(result, true)) {
		return;
	}
	if (password_required) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
		return;
	}

	finish(result, ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	pending = PENDING_SAVE_USB;
	save_commit_mask = commit_mask;
	err = submit_settings_work();
	if (err < 0) {
		pending = PENDING_NONE;
		save_complete(result, err, commit_mask, 0);
		usb_save_result_unread = true;
	}
}

static void stage_value(const request_t *request, result_t *result, int64_t now_ms)
{
	uint8_t length = request->args[0];
	uint8_t detail = 0;
	int err;
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;

	(void)now_ms;
	if (request->opcode == ZF_OP_STAGE_SSID && length > ZF_SSID_MAX_BYTES) {
		detail = ZF_DETAIL_SSID_LENGTH;
	} else if (request->opcode == ZF_OP_STAGE_PASSWORD) {
		if (length > ZF_WIFI_PASSWORD_MAX || (length && length < 8)) {
			detail = ZF_DETAIL_PASSWORD;
		} else {
			for (uint8_t i = 1; i <= length; ++i) {
				if (request->args[i] < 0x20 || request->args[i] > 0x7e) {
					detail = ZF_DETAIL_PASSWORD;
					break;
				}
			}
		}
	} else if (request->opcode == ZF_OP_STAGE_KEY && length > ZF_BLE_KEY_MAX) {
		detail = ZF_DETAIL_KEY_LENGTH;
	}
	if (detail) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, detail);
		return;
	}
	if (!zero(request->args + 1 + length, ARGS_SIZE - 1u - length)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
		return;
	}
	if (reject_if_reset_blocked(result)) {
		return;
	}
	if (reject_if_wifi_busy(result, false)) {
		return;
	}
	if (zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL) != 0) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
		return;
	}
	if (request->opcode == ZF_OP_STAGE_SSID) {
		bool changed = length != ssid_length ||
			       (length && memcmp(ssid, request->args + 1, length) != 0);

		err = zf_wifi_set_ssid(request->args + 1, length);
		if (!err) {
			edits |= EDIT_SSID;
			if (changed) {
				password_required = length != 0;
				edits &= ~EDIT_PASSWORD;
			}
			if (!length) {
				edits |= EDIT_PASSWORD;
			}
			pair_state = PAIR_UNTESTED;
		}
	} else if (request->opcode == ZF_OP_STAGE_PASSWORD) {
		if (length && !ssid_length) {
			finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
			return;
		}
		err = zf_wifi_set_password(request->args + 1, length);
		if (!err) {
			edits |= EDIT_PASSWORD;
			password_required = false;
			pair_state = PAIR_UNTESTED;
		}
	} else {
		err = zf_settings_set_ble_key(request->args + 1, length);
		if (!err) {
			edits |= EDIT_KEY;
		}
	}
	if (err == -EINVAL) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	} else {
		finish_errno(result, err);
	}
}

static void test_wifi(const request_t *request, result_t *result, int64_t now_ms)
{
	uint8_t ssid_length;

	(void)request;
	(void)now_ms;
	if (reject_if_reset_blocked(result) || reject_if_wifi_busy(result, true)) {
		return;
	}
	if (!(edits & (EDIT_SSID | EDIT_PASSWORD))) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_NOTHING_STAGED);
		return;
	}
	if (zf_settings_read_wifi(NULL, &ssid_length, NULL, NULL) != 0) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
		return;
	}
	if (!ssid_length || password_required) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
	} else {
		int err = zf_wifi_connect();

		if (err == -EAGAIN) {
			finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
		} else if (err == -EBUSY) {
			finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
		} else if (err == -EINVAL) {
			finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
		} else if (err != 0) {
			finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
		} else {
			pair_state = PAIR_TESTING;
			finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
		}
	}
}

static void scan_entry(const request_t *request, result_t *result, int64_t now_ms)
{
	uint16_t generation = (uint16_t)(request->args[1] | request->args[2] << 8);
	uint8_t ssid[ZF_SSID_MAX_BYTES] = {0};
	uint8_t length = 0;
	int8_t rssi = 0;
	uint8_t security = 0;
	int err;

	(void)now_ms;
	err = zf_wifi_scan_entry(generation, request->args[0], ssid, &length, &rssi, &security);
	if (err == -EBUSY) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
	} else if (err == -ESTALE) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_SCAN_STALE);
	} else if (err != 0) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_SCAN_INDEX);
	} else {
		finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
		zf_report_encode_scan_entry_result(result->data, generation, request->args[0], ssid, length, rssi,
						   security);
	}
}

static void cancel_wifi_test(const request_t *request, result_t *result, int64_t now_ms)
{
	int err;

	(void)request;
	(void)now_ms;
	if (!reject_if_reset_blocked(result)) {
		zf_wifi_test_cancel();
		pair_state = PAIR_UNTESTED;
		finish(result, ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
		pending = PENDING_DISCARD_USB;
		err = submit_settings_work();
		if (err < 0) {
			pending = PENDING_NONE;
			finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
			usb_save_result_unread = true;
		}
	}
}

static void start_wifi_scan(const request_t *request, result_t *result, int64_t now_ms)
{
	(void)request;
	(void)now_ms;
	if (reject_if_reset_blocked(result) || reject_if_wifi_busy(result, true)) {
		return;
	}
	int err = zf_wifi_scan_start();

	if (err == -EBUSY) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
	} else if (err != 0) {
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	} else {
		finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	}
}

static void led(const request_t *request, result_t *result, int64_t now_ms)
{
	(void)now_ms;
	if (request->args[0] > 7) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	} else if (reject_if_reset_blocked(result)) {
		return;
	} else {
		finish_errno(result, zf_led_request(request->args[0]));
	}
}

static void benchmark(const request_t *request, result_t *result, int64_t now_ms)
{
	(void)now_ms;
	if (request->args[0] > 1) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
		return;
	}
	uint32_t size = (uint32_t)request->args[1] | (uint32_t)request->args[2] << 8 |
			(uint32_t)request->args[3] << 16 | (uint32_t)request->args[4] << 24;
	bool start = request->args[0] == 1;
	int detail;

	if (reject_if_reset_blocked(result)) {
		return;
	}
	detail = zf_benchmark_request(start, size);
	if (detail == ZF_BENCHMARK_ERROR_NONE) {
		finish(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	} else if (detail == ZF_BENCHMARK_ERROR_SIZE) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, (uint8_t)detail);
	} else if (detail == ZF_BENCHMARK_ERROR_BUSY || detail == ZF_BENCHMARK_ERROR_USB) {
		finish(result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, (uint8_t)detail);
	} else {
		finish(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, (uint8_t)detail);
	}
}

/** Return requires the user's OS-eject confirmation; the native class cannot verify host cache state. */
static void msc(const request_t *request, result_t *result, int64_t now_ms)
{
	uint8_t action = request->args[0];
	int err;

	(void)now_ms;
	if (action == 1 && request->flags) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	} else if (action > 1) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	} else if (action == 0 && !(request->flags & FLAG_CONFIRM)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	} else if (reject_if_reset_blocked(result)) {
		return;
	} else {
		err = zf_storage_request(action == 1, request->transaction_id);
		if (err == -ENOMEDIUM) {
			/* No initialized card with valid geometry is a state precondition, not an execution failure. */
			finish(result, ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
		} else {
			finish_errno(result, err);
		}
	}
}

static void execute(const request_t *request, result_t *result, int64_t now_ms)
{
	const opcode_policy_t *policy;

	memset(result, 0, sizeof(*result));
	result->transaction_id = request->transaction_id;
	result->opcode = request->opcode;

	if (request->opcode == 0 || request->opcode > ZF_OP_SCAN_ENTRY) {
		finish(result, ZF_STATUS_UNSUPPORTED, ZF_ERROR_OPCODE, 0);
		return;
	}
	if (!capable(request)) {
		finish(result, ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
		return;
	}
	policy = &opcode_policy[request->opcode];
	if ((request->flags & ~policy->flags) ||
	    !zero(request->args + policy->args_used, ARGS_SIZE - policy->args_used)) {
		finish(result, ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
		return;
	}
	policy->handler(request, result, now_ms);
}

bool zf_control_usb_set(const uint8_t *payload, size_t size, int64_t now_ms)
{
	request_t request = {0};

	if (size != ZF_CONTROL_SIZE || payload[0] != ZF_CONTROL_REPORT_VERSION || payload[1] == 0) {
		return false;
	}
	if (pending == PENDING_SAVE_USB || pending == PENDING_DISCARD_USB || usb_save_result_unread) {
		return false;
	}
	zf_control_tick(now_ms);
	request.transaction_id = payload[1];
	request.opcode = payload[2];
	request.flags = payload[3];
	memcpy(request.args, payload + 4, ARGS_SIZE);
	execute(&request, &usb_result, now_ms);
	memset(&request, 0, sizeof(request));
	zf_app_wakeup();
	return true;
}

static void encode(const result_t *result, uint8_t *out, size_t data_size)
{
	out[0] = ZF_CONTROL_REPORT_VERSION;
	out[1] = result->transaction_id;
	out[2] = result->opcode;
	out[3] = result->status;
	out[4] = result->error;
	memcpy(out + 5, result->data, data_size);
}

void zf_control_usb_get(uint8_t out[ZF_CONTROL_SIZE])
{
	encode(&usb_result, out, sizeof(usb_result.data));
	usb_save_result_unread = false;
}

void zf_control_tick(int64_t now_ms)
{
	(void)now_ms;
	if (pair_state == PAIR_TESTING && !zf_wifi_test_active()) {
		pair_state = zf_wifi_test_joined() ? PAIR_TESTED : PAIR_UNTESTED;
	}
}

int zf_control_staging_status(uint8_t *flags, uint8_t *staged_state)
{
	uint8_t ssid_length;
	uint8_t password_length;
	uint8_t key_length;
	int err = zf_settings_read_wifi(NULL, &ssid_length, NULL, &password_length);

	if (!err) {
		err = zf_settings_read_ble_key(NULL, &key_length);
	}
	if (err) {
		return err;
	}
	*flags = (uint8_t)(edits << 4) | (pair_state == PAIR_TESTED ? 0x80u : 0);
	*staged_state = 0;
	if ((edits & EDIT_SSID) && !ssid_length) {
		*staged_state |= 0x01u;
	}
	if ((edits & EDIT_PASSWORD) && !password_length) {
		*staged_state |= 0x02u;
	}
	if ((edits & EDIT_KEY) && !key_length) {
		*staged_state |= 0x04u;
	}
	return 0;
}
