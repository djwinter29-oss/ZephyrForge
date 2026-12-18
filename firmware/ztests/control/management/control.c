#include <zephyr/ztest.h>
#include "management/control.h"
#include <zephyr/sys/util.h>
#include "platform/settings.h"
#include "protocol/report_codec.h"
#include <zephyr/storage/flash_map.h>
#include "control_fakes.h"
#include "../../settings_work_fake.h"

#include <errno.h>
#include <string.h>

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int read_result;
static int write_result;
static int write_calls;
static uint8_t txn;
static bool locked;
static bool settings_save_busy;

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	zassert_false(locked);
	if (read_result) {
		return read_result;
	}
	memcpy(record, flash, size);
	return 0;
}

static int flash_write(const void *record, size_t size)
{
	++write_calls;
	if (write_result == 0) {
		zassert_true(size >= sizeof(flash));
		memcpy(flash, record, sizeof(flash));
	}
	return write_result;
}

void zf_app_lock(void)
{
	zassert_false(locked);
	locked = true;
}

void zf_app_unlock(void)
{
	zassert_true(locked);
	locked = false;
}

void zf_app_wakeup(void)
{
}

/* Run the queued settings work item: write without the application lock, then report completion. */
static void complete_write(void)
{
	zassert_false(locked);
	zf_test_settings_work_run();
	zassert_false(locked);
}

int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	zassert_false(locked);
	return flash_write(record, size);
}

int zf_test_settings_save(void)
{
	return settings_save_busy ? -EBUSY : zf_settings_save();
}

static void copy_password(char out[ZF_WIFI_PASSWORD_SIZE])
{
	zassert_ok(zf_settings_read_wifi(NULL, NULL, out, NULL));
}

static uint8_t copy_ssid(uint8_t out[ZF_SSID_MAX_BYTES])
{
	uint8_t length;

	zassert_ok(zf_settings_read_wifi(out, &length, NULL, NULL));
	return length;
}

static bool key_configured(void)
{
	uint8_t length;

	zassert_ok(zf_settings_read_ble_key(NULL, &length));
	return length != 0;
}

static void before(void *fixture)
{
	(void)fixture;
	reset_control_fakes();
	memset(flash, 0xFF, sizeof(flash));
	write_result = 0;
	read_result = 0;
	write_calls = 0;
	txn = 0;
	settings_save_busy = false;
	zf_test_settings_work_reset();
	zf_settings_load();
	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, (const uint8_t *)"saved-password", 14));
	zassert_ok(zf_settings_save());
	write_calls = 0;
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	verify_control_fakes();
}

ZTEST_SUITE(control, NULL, NULL, before, after, NULL);

/* Send a USB Feature 20 request and return the result. */
static const uint8_t *usb(uint8_t opcode, uint8_t flags, const uint8_t *args, size_t args_size, int64_t now)
{
	static uint8_t result[ZF_CONTROL_SIZE];
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, ++txn ? txn : ++txn, opcode, flags};

	if (args_size) {
		memcpy(payload + 4, args, args_size);
	}
	zassert_true(zf_control_usb_set(payload, sizeof(payload), now));
	zf_control_usb_get(result);
	zassert_equal(ZF_CONTROL_REPORT_VERSION, result[0]);
	zassert_equal(payload[1], result[1]);
	zassert_equal(opcode, result[2]);
	return result;
}

static void assert_result(const uint8_t *result, uint8_t status, uint8_t error, uint8_t detail)
{
	zassert_equal(status, result[3], "status");
	zassert_equal(error, result[4], "error");
	zassert_equal(detail, result[5], "detail");
}

static const uint8_t *stage(uint8_t opcode, const char *text, int64_t now)
{
	uint8_t args[64] = {(uint8_t)strlen(text)};

	memcpy(args + 1, text, args[0]);
	return usb(opcode, 0, args, sizeof(args), now);
}

ZTEST(control, test_envelope_rejections)
{
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 0, ZF_OP_REBOOT, 1};

	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	payload[1] = 1;
	payload[0] = 1;
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	payload[0] = ZF_CONTROL_REPORT_VERSION;
	zassert_false(zf_control_usb_set(payload, sizeof(payload) - 1, 0));
}

ZTEST(control, test_initial_result_is_idle)
{
	uint8_t result[ZF_CONTROL_SIZE];

	zf_control_usb_get(result);
	zassert_equal(ZF_CONTROL_REPORT_VERSION, result[0]);
	zassert_equal(ZF_STATUS_IDLE, result[3]);
}

ZTEST(control, test_unassigned_and_unsupported_opcodes)
{
	assert_result(usb(0, 0, NULL, 0, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_OPCODE, 0);
	assert_result(usb(14, 0, NULL, 0, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_OPCODE, 0);
	assert_result(usb(ZF_OP_SCAN_ENTRY + 1, 0, NULL, 0, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_OPCODE, 0);
#if !IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	assert_result(usb(ZF_OP_BENCHMARK, 0, NULL, 0, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
#endif
}

ZTEST(control, test_msc_is_unsupported_when_storage_or_usb_export_is_not_built)
{
#if !IS_ENABLED(CONFIG_ZF_STORAGE) || !IS_ENABLED(CONFIG_ZF_USB_MSC)
	const uint8_t enable[1] = {1};

	assert_result(usb(ZF_OP_MSC, 0, enable, sizeof(enable), 0),
		      ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
#else
	ztest_test_skip();
#endif
}

ZTEST(control, test_led_admission_and_invalid_arguments)
{
	const uint8_t blue = 4;
	const uint8_t invalid = 8;
	const uint8_t tail[] = {1, 1};

	expect_led_request(blue, 0);
	assert_result(usb(ZF_OP_LED, 0, &blue, 1, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_led_request(blue, -EBUSY);
	assert_result(usb(ZF_OP_LED, 0, &blue, 1, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
	expect_led_request(blue, -ENODEV);
	assert_result(usb(ZF_OP_LED, 0, &blue, 1, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	assert_result(usb(ZF_OP_LED, 0, &invalid, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	assert_result(usb(ZF_OP_LED, 1, &blue, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(usb(ZF_OP_LED, 0, tail, sizeof(tail), 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
}

ZTEST(control, test_benchmark_admission_size_and_transport_rules)
{
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	const uint8_t start[5] = {1, 32, 0, 0, 0};
	const uint8_t invalid[5] = {1, 1, 4, 0, 0};

	expect_benchmark_request(true, 32, 0);
	assert_result(usb(ZF_OP_BENCHMARK, 0, start, sizeof(start), 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_benchmark_request(false, 0, 0);
	assert_result(usb(ZF_OP_BENCHMARK, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_benchmark_request(true, 1025, ZF_BENCHMARK_ERROR_SIZE);
	assert_result(usb(ZF_OP_BENCHMARK, 0, invalid, sizeof(invalid), 0),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 3);
	assert_result(usb(ZF_OP_BENCHMARK, 1, start, sizeof(start), 0),
		      ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	expect_benchmark_request(true, 32, 1);
	assert_result(usb(ZF_OP_BENCHMARK, 0, start, sizeof(start), 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 1);
	expect_benchmark_request(true, 32, 2);
	assert_result(usb(ZF_OP_BENCHMARK, 0, start, sizeof(start), 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 2);
	expect_benchmark_request(true, 32, 4);
	assert_result(usb(ZF_OP_BENCHMARK, 0, start, sizeof(start), 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 4);
#endif
}

ZTEST(control, test_msc_requires_confirmed_return_and_rejects_malformed_or_unsafe_actions)
{
#if IS_ENABLED(CONFIG_ZF_STORAGE) && IS_ENABLED(CONFIG_ZF_USB_MSC)
	const uint8_t enable[1] = {1};
	const uint8_t invalid[1] = {2};

	assert_result(usb(ZF_OP_MSC, 0, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	assert_result(usb(ZF_OP_MSC, 1, enable, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(usb(ZF_OP_MSC, 1, invalid, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	expect_storage_request(0);
	assert_result(usb(ZF_OP_MSC, 0, enable, 1, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_storage_request(-EBUSY);
	assert_result(usb(ZF_OP_MSC, 1, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
	expect_storage_request(-ENOMEDIUM);
	assert_result(usb(ZF_OP_MSC, 0, enable, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	expect_storage_request(-EIO);
	assert_result(usb(ZF_OP_MSC, 0, enable, 1, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
#else
	ztest_test_skip();
#endif
}

ZTEST(control, test_reboot_and_save_do_not_run_while_storage_is_busy_or_usb_owned)
{
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	const uint8_t settings[4] = {0, 0, 0, 0};

	strict_storage_in_use();
	expect_storage_in_use(true);
	expect_storage_in_use(true);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 1);
	assert_result(usb(ZF_OP_SAVE, 0, settings, sizeof(settings), 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 1);
	zassert_equal(0, write_calls);
#else
	ztest_test_skip();
#endif
}

ZTEST(control, test_reboot_requires_confirmation_and_clean_args)
{
	const uint8_t junk[1] = {1};

	assert_result(usb(ZF_OP_REBOOT, 0, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	assert_result(usb(ZF_OP_REBOOT, 3, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(usb(ZF_OP_REBOOT, 1, junk, 1, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_scheduled_usb_reboot_reserves_storage_and_keeps_reads_available)
{
	const uint8_t save_args[5] = {0};
	uint8_t result[ZF_CONTROL_SIZE];

	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_control_usb_get(result);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	zf_control_usb_get(result);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
#if IS_ENABLED(CONFIG_ZF_STORAGE) && IS_ENABLED(CONFIG_ZF_USB_MSC)
	const uint8_t export[1] = {1};

	assert_result(usb(ZF_OP_MSC, 0, export, sizeof(export), 10),
		      ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	const uint8_t start[5] = {1, 32, 0, 0, 0};

	assert_result(usb(ZF_OP_BENCHMARK, 0, start, sizeof(start), 10),
		      ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
#endif
	assert_result(usb(ZF_OP_SAVE, 0, save_args, sizeof(save_args), 10),
		      ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
	assert_result(usb(ZF_OP_REBOOT, 0, NULL, 0, 10), ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	assert_result(usb(ZF_OP_SAVE, 1, NULL, 0, 10), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
	zassert_equal(0, write_calls);
	expect_wifi_scan_entry(-ESTALE);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, NULL, 0, 10),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_SCAN_STALE);
}

ZTEST(control, test_save_settings_without_commit)
{
	const uint8_t args[4] = {0};
	const uint8_t *result;

	expect_board_schedule_reboot(0);
	result = usb(ZF_OP_SAVE, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(0, result[6]);
	zassert_equal(0, result[7]);
	zassert_equal(ZF_WIRELESS_WIFI, result[8]);
	zassert_equal(0, result[9]);
	zassert_equal(1, write_calls);
	zassert_equal(1, zf_wifi_settings_complete_fake.call_count);
	zassert_equal(0, zf_wifi_settings_complete_fake.arg0_val);
	zf_settings_load();
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	zassert_equal(4, copy_ssid(ssid));
}

ZTEST(control, test_save_rejects_bad_arguments_and_forced_flag)
{
	const uint8_t bad_clock[4] = {80, 0, 0, 3};
	const uint8_t sd_profile[4] = {0, 0, 1, 3};
	const uint8_t switch_bits[4] = {0, 0, 0, 7};
	uint8_t trailing[5] = {0, 0, 0, 3, 1};

	assert_result(usb(ZF_OP_SAVE, 1, NULL, 0, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
	assert_result(usb(ZF_OP_SAVE, 4, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(usb(ZF_OP_SAVE, 0, trailing, sizeof(trailing), 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(usb(ZF_OP_SAVE, 0, bad_clock, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	assert_result(usb(ZF_OP_SAVE, 0, sd_profile, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	assert_result(usb(ZF_OP_SAVE, 0, switch_bits, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	zassert_equal(0, write_calls);
}

ZTEST(control, test_save_flash_failure_resets_defaults_and_reboots)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	uint8_t flags;
	uint8_t staged_state;

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "unsaved-password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	write_result = -EIO;
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED,
		      ZF_DETAIL_SAVE_FAILED_REBOOT_SCHEDULED);
	zassert_equal(1, zf_wifi_settings_complete_fake.call_count);
	zassert_equal(-EIO, zf_wifi_settings_complete_fake.arg0_val);
	zassert_ok(zf_control_staging_status(&flags, &staged_state));
	zassert_equal(0, flags);
	zassert_equal(0, staged_state);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_completed_save_result_survives_later_usb_commands)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	uint8_t result[ZF_CONTROL_SIZE];
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 0x7Fu, ZF_OP_SCAN_ENTRY, 0};

	zf_test_settings_work_defer(true);
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_equal(0, write_calls);
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	expect_board_schedule_reboot(0);
	complete_write();
	zassert_equal(1, write_calls);
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	zf_control_usb_get(result);
	zassert_equal(ZF_OP_SAVE, result[2]);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_control_usb_get(result);
	zassert_equal(ZF_OP_SAVE, result[2]);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_scan_entry(-ESTALE);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, NULL, 0, 0),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_SCAN_STALE);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_save_reboot_failure_keeps_verified_record)
{
	const uint8_t args[4] = {0, 0, 0, 0};

	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 0, args, sizeof(args), 0),
		      ZF_STATUS_FAILED, ZF_ERROR_FAILED, ZF_DETAIL_SAVED_REBOOT_FAILED);
	zassert_equal(1, write_calls);
}

ZTEST(control, test_save_response_metadata_is_protected_by_the_pending_reservation)
{
	uint8_t result[ZF_CONTROL_SIZE];
	uint8_t request[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 0x7Fu, ZF_OP_STAGE_SSID, 0};

	assert_result(stage(ZF_OP_STAGE_KEY, "key", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_test_settings_work_defer(true);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_false(zf_control_usb_set(request, sizeof(request), 0));
	request[2] = ZF_OP_STAGE_KEY;
	zassert_false(zf_control_usb_set(request, sizeof(request), 0));
	request[2] = ZF_OP_CANCEL_TEST;
	zassert_false(zf_control_usb_set(request, sizeof(request), 0));
	expect_board_schedule_reboot(0);
	complete_write();
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, result[8]);
	zassert_equal(4, result[9]);
	zassert_equal(4, flash[8]);
	zassert_equal(3, flash[105]);
	assert_result(usb(ZF_OP_STAGE_SSID, 0, (const uint8_t[64]){0}, 64, 0),
		      ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_accepted_save_preserves_edits_until_worker_runs)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t result[ZF_CONTROL_SIZE];

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "accepted-password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_test_settings_work_defer(true);
	assert_result(usb(ZF_OP_SAVE, 0, args, sizeof(args), 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zf_control_tick(600000);
	expect_board_schedule_reboot(0);
	complete_write();
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	copy_password(password);
	zassert_str_equal("accepted-password", password);
}

ZTEST(control, test_save_queue_failure_schedules_reboot_without_a_write)
{
	uint8_t save[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 1, ZF_OP_SAVE, 0};
	uint8_t reboot[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 2, ZF_OP_REBOOT, 1};
	uint8_t result[ZF_CONTROL_SIZE];

	zf_test_settings_work_fail(-EIO);
	expect_board_schedule_reboot(0);
	zassert_true(zf_control_usb_set(save, sizeof(save), 0));
	zassert_false(zf_control_usb_set(reboot, sizeof(reboot), 0));
	zf_control_usb_get(result);
	zassert_equal(ZF_OP_SAVE, result[2]);
	assert_result(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, ZF_DETAIL_SAVE_FAILED_REBOOT_SCHEDULED);
	zassert_equal(0, write_calls);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_save_queue_and_reboot_failure_preserve_cached_edits)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t flags_before;
	uint8_t state_before;
	uint8_t flags;
	uint8_t state;

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "unsaved-password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_ok(zf_settings_set_ble_key((const uint8_t[]){1}, 1));
	zassert_ok(zf_control_staging_status(&flags_before, &state_before));
	zf_test_settings_work_fail(-EIO);
	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 0, args, sizeof(args), 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(0, write_calls);
	zassert_equal(4, copy_ssid(ssid));
	zassert_mem_equal("home", ssid, 4);
	copy_password(password);
	zassert_str_equal("unsaved-password", password);
	zassert_true(key_configured());
	zassert_equal(0, zf_wifi_settings_complete_fake.call_count);
	zassert_ok(zf_control_staging_status(&flags, &state));
	zassert_equal(flags_before, flags);
	zassert_equal(state_before, state);
	zassert_ok(zf_settings_load());
	zassert_equal(4, copy_ssid(ssid));
	zassert_mem_equal("home", ssid, 4);
	copy_password(password);
	zassert_str_equal("saved-password", password);
	zassert_false(key_configured());
}

ZTEST(control, test_busy_save_and_reboot_failure_preserve_edit_metadata)
{
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t saved[sizeof(flash)];
	uint8_t flags_before;
	uint8_t state_before;
	uint8_t flags;
	uint8_t state;

	memcpy(saved, flash, sizeof(saved));
	assert_result(stage(ZF_OP_STAGE_PASSWORD, "unsaved-password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	assert_result(stage(ZF_OP_STAGE_KEY, "", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_connect(0);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_test_joined(true);
	zf_control_tick(5);
	zassert_ok(zf_control_staging_status(&flags_before, &state_before));
	zassert_true(flags_before & 0x80);
	zassert_not_equal(0, state_before);

	settings_save_busy = true;
	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 10), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(0, write_calls);
	zassert_mem_equal(saved, flash, sizeof(saved));
	zassert_equal(4, copy_ssid(ssid));
	zassert_mem_equal("home", ssid, 4);
	copy_password(password);
	zassert_str_equal("unsaved-password", password);
	zassert_false(key_configured());
	zassert_equal(1, zf_wifi_settings_complete_fake.call_count);
	zassert_equal(-EBUSY, zf_wifi_settings_complete_fake.arg0_val);
	zassert_ok(zf_control_staging_status(&flags, &state));
	zassert_equal(flags_before, flags);
	zassert_equal(state_before, state);

	settings_save_busy = false;
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 20), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(1, write_calls);
	zassert_ok(zf_control_staging_status(&flags, &state));
	zassert_equal(0, flags);
	zassert_equal(0, state);
}

ZTEST(control, test_edited_values_save_without_commit_flag)
{
	const uint8_t args[4] = {0, 0, 0, 0};

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(1, write_calls);
}

ZTEST(control, test_commit_rejects_empty_ssid_with_nonempty_password)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];

	assert_result(stage(ZF_OP_STAGE_SSID, "", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	assert_result(stage(ZF_OP_STAGE_PASSWORD, "password", 0),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
	zassert_equal(0, write_calls);
	zassert_equal(0, copy_ssid(ssid));
}

ZTEST(control, test_commit_new_network_and_key)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	uint8_t key_args[64] = {32};
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	const uint8_t *result;

	memset(key_args + 1, 0x5A, 32);
	stage(ZF_OP_STAGE_SSID, "lab", 0);
	assert_result(usb(ZF_OP_SAVE, 2, args, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
	stage(ZF_OP_STAGE_PASSWORD, "lab-password", 0);
	assert_result(usb(ZF_OP_STAGE_KEY, 0, key_args, sizeof(key_args), 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	result = usb(ZF_OP_SAVE, 2, args, 4, 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(7, result[9]);
	zf_settings_load();
	uint8_t ssid_length = copy_ssid(ssid);
	copy_password(password);
	zassert_equal(3, ssid_length);
	zassert_mem_equal("lab", ssid, 3);
	zassert_str_equal("lab-password", password);
	zassert_true(key_configured());
	for (size_t i = 0; i < 32; ++i) {
		zassert_equal(0x5A, flash[106 + i]);
	}
}

ZTEST(control, test_edits_do_not_expire)
{
	uint8_t flags;
	uint8_t staged_state;

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	zf_control_tick(600000);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0x20, flags);
	zassert_equal(0, staged_state);
}

ZTEST(control, test_stage_validation)
{
	uint8_t args[64] = {33};
	uint8_t trailing[64] = {2, 'a', 'b', 'c'};

	assert_result(usb(ZF_OP_STAGE_SSID, 0, args, sizeof(args), 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_SSID_LENGTH);
	assert_result(usb(ZF_OP_STAGE_SSID, 0, trailing, sizeof(trailing), 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED,
		      0);
	assert_result(usb(ZF_OP_STAGE_SSID, 1, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(stage(ZF_OP_STAGE_PASSWORD, "short", 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_PASSWORD);
	args[0] = 64;
	assert_result(usb(ZF_OP_STAGE_KEY, 0, args, sizeof(args), 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_KEY_LENGTH);
}

ZTEST(control, test_stage_busy_during_test)
{
	strict_wifi_test_active();
	expect_wifi_test_active(true);
	assert_result(stage(ZF_OP_STAGE_SSID, "lab", 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
}

ZTEST(control, test_wifi_test_starts_candidate_and_marks_tested)
{
	uint8_t flags;
	uint8_t staged_state;

	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_NOTHING_STAGED);
	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	expect_wifi_connect(0);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_test_joined(true);
	zf_control_tick(5);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0xA0, flags);
	assert_result(usb(ZF_OP_STAGE_KEY, 0, (const uint8_t[64]){0}, 64, 5),
		      ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0xE0, flags);
	expect_wifi_connect(-EIO);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	expect_wifi_connect(-EBUSY);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
	expect_wifi_connect(-EAGAIN);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, 0);
	expect_wifi_connect(-EINVAL);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_PAIR_INCOMPLETE);
}

ZTEST(control, test_edit_invalidates_a_join_finishing_during_command_admission)
{
	uint8_t flags;
	uint8_t staged_state;

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	expect_wifi_connect(0);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	/* The join finishes between the pre-command tick and the edit's busy check. */
	expect_wifi_test_active(true);
	expect_wifi_test_active(false);
	assert_result(stage(ZF_OP_STAGE_PASSWORD, "replacement", 1), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_control_tick(2);
	zassert_ok(zf_control_staging_status(&flags, &staged_state));
	zassert_false(flags & 0x80u, "the old join cannot validate the replacement password");
}

ZTEST(control, test_wifi_test_and_scan_busy)
{
	strict_wifi_test_active();
	strict_wifi_scan_active();
	expect_wifi_test_active(true);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
	expect_wifi_test_active(false);
	expect_wifi_scan_active(true);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
	expect_wifi_test_active(true);
	assert_result(usb(ZF_OP_SCAN, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
	expect_wifi_test_active(false);
	expect_wifi_scan_active(true);
	assert_result(usb(ZF_OP_SCAN, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
}

ZTEST(control, test_commit_busy_while_test_active)
{
	const uint8_t args[4] = {0, 0, 0, 0};

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	strict_wifi_test_active();
	expect_wifi_test_active(true);
	assert_result(usb(ZF_OP_SAVE, 2, args, 4, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
}

ZTEST(control, test_cancel_test_discards_stage)
{
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t flags;
	uint8_t staged_state;
	uint8_t result[ZF_CONTROL_SIZE];

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	zf_test_settings_work_defer(true);
	expect_wifi_test_cancel();
	assert_result(usb(ZF_OP_CANCEL_TEST, 0, NULL, 0, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	copy_password(password);
	zassert_str_equal("password", password);
	complete_write();
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	copy_password(password);
	zassert_str_equal("saved-password", password);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0, flags);
	zassert_equal(0, staged_state);
}

ZTEST(control, test_discard_reports_flash_read_failure)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t flags;
	uint8_t staged_state;

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	expect_wifi_connect(0);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_test_joined(true);
	zf_control_tick(5);
	read_result = -EIO;
	expect_wifi_test_cancel();
	assert_result(usb(ZF_OP_CANCEL_TEST, 0, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(1, zf_wifi_settings_complete_fake.call_count);
	zassert_equal(-EIO, zf_wifi_settings_complete_fake.arg0_val);
	zassert_equal(0, copy_ssid(ssid));
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0, flags & 0x80);
}

ZTEST(control, test_failed_discard_clears_obsolete_pair_requirement)
{
	static const int errors[] = {-EIO, -EBUSY, 0};
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t flags;
	uint8_t staged_state;

	for (size_t i = 0; i < ARRAY_SIZE(errors); ++i) {
		read_result = 0;
		zassert_ok(zf_settings_load());
		zf_control_init();
		assert_result(stage(ZF_OP_STAGE_SSID, "lab", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
		read_result = errors[i];
		if (!read_result) {
			flash[0] = 0;
		}
		expect_wifi_test_cancel();
		assert_result(usb(ZF_OP_CANCEL_TEST, 0, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
		zassert_equal(0, copy_ssid(ssid));
		zf_control_staging_status(&flags, &staged_state);
		zassert_equal(0, flags);
		zassert_equal(0, staged_state);
		expect_board_schedule_reboot(0);
		assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	}
}

ZTEST(control, test_discard_submission_failure_preserves_pending_pair)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t flags;
	uint8_t staged_state;

	assert_result(stage(ZF_OP_STAGE_SSID, "lab", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_test_settings_work_fail(-EIO);
	expect_wifi_test_cancel();
	assert_result(usb(ZF_OP_CANCEL_TEST, 0, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(3, copy_ssid(ssid));
	zassert_mem_equal("lab", ssid, 3);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0x10, flags);
	zf_test_settings_work_fail(0);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 0),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
}

ZTEST(control, test_changed_ssid_clears_password_and_requires_explicit_replacement)
{
	char password[ZF_WIFI_PASSWORD_SIZE];

	assert_result(stage(ZF_OP_STAGE_SSID, "lab", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	copy_password(password);
	zassert_str_equal("", password);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 0),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_PAIR_INCOMPLETE);
	assert_result(stage(ZF_OP_STAGE_PASSWORD, "", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_SAVE, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_scan_start_and_entry)
{
	const uint8_t stale[3] = {0, 8, 0};
	const uint8_t out_of_range[3] = {2, 7, 0};
	const uint8_t entry[3] = {1, 7, 0};
	uint8_t ssid[ZF_SSID_MAX_BYTES] = {'c', 'a', 'f', 'e'};
	uint8_t length = 4;
	int8_t rssi = -61;
	uint8_t security = 3;
	const uint8_t *result;

	expect_wifi_scan_start(0);
	assert_result(usb(ZF_OP_SCAN, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_scan_entry(-ESTALE);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, stale, 3, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_SCAN_STALE);
	expect_wifi_scan_entry(-EINVAL);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, out_of_range, 3, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_SCAN_INDEX);
	expect_wifi_scan_entry(0);
	scan_output_ssid(ssid, 32);
	scan_output_ssid_length(&length);
	scan_output_rssi(&rssi);
	scan_output_security(&security);
	result = usb(ZF_OP_SCAN_ENTRY, 0, entry, 3, 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 7);
	zassert_equal(0, result[6]);
	zassert_equal(1, result[7]);
	zassert_equal(4, result[8]);
	zassert_mem_equal("cafe", result + 9, 4);
	zassert_equal((uint8_t)-61, result[41]);
	zassert_equal(3, result[42]);
	expect_wifi_test_active(false);
	expect_wifi_scan_active(false);
	expect_wifi_scan_start(-EBUSY);
	assert_result(usb(ZF_OP_SCAN, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
}

ZTEST(control, test_save_reports_failed_but_keeps_committed_settings_when_reboot_fails)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	char password[ZF_WIFI_PASSWORD_SIZE];

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 2, args, sizeof(args), 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED,
		      ZF_DETAIL_SAVED_REBOOT_FAILED);
	/* The record is already persisted; only the reboot scheduling failed. */
	zassert_equal(1, write_calls);
	zf_settings_load();
	copy_password(password);
	zassert_str_equal("password", password);
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_commit_busy_while_scan_active)
{
	const uint8_t args[4] = {0, 0, 0, 0};

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	strict_wifi_scan_active();
	expect_wifi_scan_active(true);
	assert_result(usb(ZF_OP_SAVE, 2, args, sizeof(args), 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SCAN_ACTIVE);
	zassert_equal(0, write_calls);
}

ZTEST(control, test_scan_entry_clamps_driver_reported_oversize_ssid)
{
	const uint8_t entry[3] = {1, 7, 0};
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t length = 255;
	int8_t rssi = -50;
	uint8_t security = 4;
	const uint8_t *result;

	memset(ssid, 's', sizeof(ssid));
	expect_wifi_scan_entry(0);
	scan_output_ssid(ssid, sizeof(ssid));
	scan_output_ssid_length(&length);
	scan_output_rssi(&rssi);
	scan_output_security(&security);
	result = usb(ZF_OP_SCAN_ENTRY, 0, entry, sizeof(entry), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 7);
	/* The reported length is clamped to the wire field: the copy cannot reach rssi or security. */
	zassert_equal(ZF_SSID_MAX_BYTES, result[8]);
	for (size_t i = 0; i < ZF_SSID_MAX_BYTES; ++i) {
		zassert_equal('s', result[9 + i]);
	}
	zassert_equal((uint8_t)-50, result[41]);
	zassert_equal(4, result[42]);
}

ZTEST(control, test_scan_entry_rejects_stale_state_and_failed_reads)
{
	const uint8_t entry[3] = {1, 7, 0};

	expect_wifi_scan_entry(-EBUSY);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, entry, sizeof(entry), 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY,
		      ZF_DETAIL_SCAN_ACTIVE);
	expect_wifi_scan_entry(-ESTALE);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, entry, sizeof(entry), 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_SCAN_STALE);
	expect_wifi_scan_entry(-EINVAL);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, entry, sizeof(entry), 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_SCAN_INDEX);
}

ZTEST(control, test_commit_zero_length_key_clears_stored_key)
{
	const uint8_t args[4] = {0, 0, 0, 0};
	uint8_t clear[64] = {0};
	const uint8_t *result;

	assert_result(usb(ZF_OP_STAGE_KEY, 0, clear, sizeof(clear), 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	result = usb(ZF_OP_SAVE, 2, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(4, result[9]);
	/* Clearing must not install the staged (zero-filled) key as a configured one. */
	zf_settings_load();
	zassert_false(key_configured());
}

ZTEST(control, test_stage_accepts_maximum_length_ssid_and_password)
{
	uint8_t args[64] = {ZF_SSID_MAX_BYTES};
	const uint8_t *result;

	memset(args + 1, 'a', ZF_SSID_MAX_BYTES);
	result = usb(ZF_OP_STAGE_SSID, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	args[0] = ZF_WIFI_PASSWORD_MAX;
	memset(args + 1, 'p', ZF_WIFI_PASSWORD_MAX);
	result = usb(ZF_OP_STAGE_PASSWORD, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}
