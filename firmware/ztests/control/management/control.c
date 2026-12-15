#include <zephyr/ztest.h>
#include "management/control.h"
#include <zephyr/sys/util.h>
#include "settings/settings.h"
#include "protocol/report_codec.h"
#include "management/credential_stage.h"
#include "settings/settings_flash.h"
#include "control_fakes.h"

#include <errno.h>
#include <string.h>

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int write_result;
static int write_calls;
static uint8_t txn;
static uint8_t queued[ZF_SETTINGS_RECORD_SIZE];
static zf_settings_save_done_t queued_done;
static bool defer_writes;
static bool locked;
static int settings_save_result;
static int queue_error;

int zf_settings_flash_read(uint8_t *record, size_t size)
{
	memcpy(record, flash, size);
	return 0;
}

int zf_settings_flash_write(const uint8_t *record, size_t size)
{
	++write_calls;
	if (write_result == 0) {
		memcpy(flash, record, size);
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
	zf_settings_save_done_t done = queued_done;

	zassert_not_null(done);
	zassert_false(locked);
	queued_done = NULL;
	done(zf_settings_flash_write(queued, sizeof(queued)));
	zassert_false(locked);
}

int zf_settings_flash_write_async(const uint8_t *record, size_t size, zf_settings_save_done_t done)
{
	if (queue_error != 0) {
		return queue_error;
	}
	zassert_equal(sizeof(queued), size);
	zassert_is_null(queued_done);
	memcpy(queued, record, size);
	queued_done = done;
	if (!defer_writes) {
		complete_write();
	}
	return 0;
}

static void settings_saved(int err)
{
	settings_save_result = err;
}

static int save_settings(void)
{
	settings_save_result = -EINPROGRESS;
	int err = zf_settings_save_async(settings_saved);

	return err != 0 ? err : settings_save_result;
}

static void before(void *fixture)
{
	(void)fixture;
	reset_control_fakes();
	memset(flash, 0xFF, sizeof(flash));
	write_result = 0;
	write_calls = 0;
	txn = 0;
	queued_done = NULL;
	defer_writes = false;
	queue_error = 0;
	zf_settings_load();
	zassert_true(zf_settings_set_wifi_ssid_bytes((const uint8_t *)"home", 4));
	zassert_true(zf_settings_set_wifi_password("saved-password"));
	zassert_equal(0, save_settings());
	write_calls = 0;
	queued_done = NULL;
	defer_writes = false;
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
	uint8_t payload[ZF_CONTROL_SIZE] = {1, ++txn ? txn : ++txn, opcode, flags};

	if (args_size) {
		memcpy(payload + 4, args, args_size);
	}
	zassert_true(zf_control_usb_set(payload, sizeof(payload), now));
	zf_control_usb_get(result);
	zassert_equal(1, result[0]);
	zassert_equal(payload[1], result[1]);
	zassert_equal(opcode, result[2]);
	return result;
}

static const uint8_t *ble(uint8_t opcode, uint8_t flags, const uint8_t *args, int64_t now)
{
	static uint8_t result[ZF_BLE_CONTROL_SIZE];
	uint8_t request[ZF_BLE_CONTROL_SIZE] = {1, ++txn ? txn : ++txn, opcode, flags};

	if (args) {
		memcpy(request + 4, args, 5);
	}
	zassert_true(zf_control_ble_envelope(request, sizeof(request)));
	zassert_true(zf_control_ble_execute(request, now));
	zf_control_ble_get(result);
	zassert_equal(request[1], result[1]);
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
	uint8_t payload[ZF_CONTROL_SIZE] = {1, 0, ZF_OP_REBOOT, 1};

	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	payload[1] = 1;
	payload[0] = 2;
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	payload[0] = 1;
	zassert_false(zf_control_usb_set(payload, sizeof(payload) - 1, 0));
	zassert_false(zf_control_ble_envelope(payload, 8));
	zassert_false(zf_control_ble_envelope((const uint8_t[9]){1, 0}, 9));
}

ZTEST(control, test_initial_result_is_idle)
{
	uint8_t result[ZF_CONTROL_SIZE];

	zf_control_usb_get(result);
	zassert_equal(1, result[0]);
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
	assert_result(ble(ZF_OP_BENCHMARK, 0, NULL, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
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
	assert_result(ble(ZF_OP_MSC, 0, enable, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
#else
	ztest_test_skip();
#endif
}

ZTEST(control, test_reboot_and_save_do_not_run_while_storage_is_busy_or_usb_owned)
{
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	const uint8_t settings[4] = {240, 0, 0, 3};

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

ZTEST(control, test_scheduled_usb_reboot_reserves_storage_across_transports_and_keeps_reads_available)
{
	const uint8_t save_args[5] = {80, 0, 0, 3, 0};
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
	assert_result(ble(ZF_OP_REBOOT, 1, NULL, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
	assert_result(ble(ZF_OP_SAVE, 0, save_args, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
	assert_result(usb(ZF_OP_REBOOT, 0, NULL, 0, 10), ZF_STATUS_INVALID, ZF_ERROR_CONFIRMATION, 0);
	assert_result(usb(ZF_OP_SAVE, 1, NULL, 0, 10), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
	zassert_equal(0, write_calls);
	expect_wifi_scan_entry(-ESTALE);
	assert_result(usb(ZF_OP_SCAN_ENTRY, 0, NULL, 0, 10),
		      ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_SCAN_STALE);
}

ZTEST(control, test_scheduled_ble_save_reserves_usb_storage_and_preserves_its_result)
{
	const uint8_t args[5] = {80, 0, 0, 3, 0};
	uint8_t result[ZF_BLE_CONTROL_SIZE];

	expect_board_schedule_reboot(0);
	assert_result(ble(ZF_OP_SAVE, 0, args, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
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
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 10), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
	zassert_equal(1, write_calls);
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_sysclk());
	zf_control_ble_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
}

ZTEST(control, test_save_settings_without_commit)
{
	const uint8_t args[4] = {160, 0, 0, ZF_WIRELESS_BLE};
	const uint8_t *result;

	expect_board_schedule_reboot(0);
	result = usb(ZF_OP_SAVE, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 160);
	zassert_equal(0, result[6]);
	zassert_equal(0, result[7]);
	zassert_equal(ZF_WIRELESS_BLE, result[8]);
	zassert_equal(0, result[9]);
	zassert_equal(1, write_calls);
	zf_settings_load();
	zassert_equal(ZF_SYSCLK_160MHZ, zf_settings_sysclk());
	zassert_equal(ZF_WIRELESS_BLE, zf_settings_radios());
}

ZTEST(control, test_save_rejects_bad_arguments_and_forced_flag)
{
	const uint8_t bad_clock[4] = {100, 0, 0, 3};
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

ZTEST(control, test_save_flash_failure_discards)
{
	const uint8_t args[4] = {80, 0, 0, 3};

	write_result = -EIO;
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_save_reports_persisted_settings_when_reboot_scheduling_fails)
{
	const uint8_t args[4] = {80, 0, 0, 3};

	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 0, args, sizeof(args), 0),
		      ZF_STATUS_FAILED, ZF_ERROR_FAILED, ZF_DETAIL_SAVED_REBOOT_FAILED);
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_sysclk());
}

ZTEST(control, test_usb_save_is_pending_without_the_lock_and_blocks_reset_class_commands)
{
	const uint8_t args[5] = {80, 0, 0, 3, 0};
	uint8_t result[ZF_CONTROL_SIZE];

	defer_writes = true;
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_equal(0, write_calls);
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	assert_result(ble(ZF_OP_SAVE, 0, args, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SAVE_PENDING);
	assert_result(ble(ZF_OP_REBOOT, 1, NULL, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SAVE_PENDING);
	expect_board_schedule_reboot(0);
	complete_write();
	zassert_equal(1, write_calls);
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_sysclk());
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
	zassert_equal(3, result[8]);
}

ZTEST(control, test_ble_save_stays_pending_until_the_write_fails_and_discards)
{
	const uint8_t args[5] = {80, 0, 0, 3, 0};
	uint8_t result[ZF_BLE_CONTROL_SIZE];

	defer_writes = true;
	write_result = -EIO;
	assert_result(ble(ZF_OP_SAVE, 0, args, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_true(zf_control_ble_busy());
	complete_write();
	zassert_false(zf_control_ble_busy());
	zf_control_ble_get(result);
	assert_result(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_usb_receives_busy_while_ble_save_is_pending)
{
	const uint8_t args[5] = {80, 0, 0, 3, 0};
	const uint8_t request[ZF_CONTROL_SIZE] = {1, 0x61, ZF_OP_REBOOT, 1};
	uint8_t usb_result[ZF_CONTROL_SIZE];
	uint8_t ble_result[ZF_BLE_CONTROL_SIZE];

	defer_writes = true;
	assert_result(ble(ZF_OP_SAVE, 0, args, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_true(zf_control_usb_set(request, sizeof(request), 0));
	zf_control_usb_get(usb_result);
	assert_result(usb_result, ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_SAVE_PENDING);
	zf_control_ble_get(ble_result);
	assert_result(ble_result, ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	complete_write();
}

ZTEST(control, test_completed_save_result_survives_later_usb_commands)
{
	const uint8_t args[4] = {80, 0, 0, 3};
	uint8_t result[ZF_CONTROL_SIZE];
	uint8_t payload[ZF_CONTROL_SIZE] = {1, 0x7Fu, ZF_OP_REBOOT, 1};

	defer_writes = true;
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	expect_board_schedule_reboot(0);
	complete_write();
	zf_control_usb_get(result);
	zassert_equal(ZF_OP_SAVE, result[2]);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
	zf_control_usb_get(result);
	zassert_equal(ZF_OP_SAVE, result[2]);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_sysclk());
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_usb_save_result_is_not_replaced_by_a_ble_save)
{
	const uint8_t ble_request[ZF_BLE_CONTROL_SIZE] = {1, 0x52, ZF_OP_SAVE, 0, 160, 0, 0, 3, 0};
	uint8_t payload[ZF_CONTROL_SIZE] = {1, 0x51, ZF_OP_SAVE, 0, 80, 0, 0, 3};
	uint8_t result[ZF_CONTROL_SIZE];

	defer_writes = true;
	write_result = -EIO;
	zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
	complete_write();

	defer_writes = false;
	write_result = 0;
	expect_board_schedule_reboot(0);
	zassert_true(zf_control_ble_execute(ble_request, 1));
	zf_control_usb_get(result);
	zassert_equal(0x51, result[1]);
	assert_result(result, ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
}

ZTEST(control, test_unchanged_ble_save_completes_without_a_flash_write)
{
	const uint8_t request[ZF_BLE_CONTROL_SIZE] = {1, 0x53, ZF_OP_SAVE, 0, 0, 0, 0,
							ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, 0};
	uint8_t result[ZF_BLE_CONTROL_SIZE];

	zassert_equal(0, write_calls);
	expect_board_schedule_reboot(0);
	zassert_true(zf_control_ble_execute(request, 1));
	zf_control_ble_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(0, write_calls);
}

ZTEST(control, test_staging_is_blocked_while_save_is_in_flight)
{
	const uint8_t args[4] = {80, 0, 0, 3};
	uint8_t result[ZF_CONTROL_SIZE];
	uint8_t payload[ZF_CONTROL_SIZE] = {1, 0x7Fu, ZF_OP_STAGE_SSID, 0};

	defer_writes = true;
	assert_result(usb(ZF_OP_SAVE, 0, args, sizeof(args), 0), ZF_STATUS_PENDING, ZF_ERROR_NONE, 0);
	zassert_false(zf_control_usb_set(payload, sizeof(payload), 0));
	expect_board_schedule_reboot(0);
	complete_write();
	zf_control_usb_get(result);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
	assert_result(usb(ZF_OP_STAGE_SSID, 0, (const uint8_t[64]){0}, 64, 0),
		      ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_REBOOT_PENDING);
}

ZTEST(control, test_save_queue_failure_discards_without_a_write)
{
	const uint8_t args[4] = {80, 0, 0, 3};

	queue_error = -EIO;
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	zassert_equal(0, write_calls);
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_staged_values_require_commit_flag)
{
	const uint8_t args[4] = {0, 0, 0, 3};

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	assert_result(usb(ZF_OP_SAVE, 0, args, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_COMMIT_FLAG);
}

ZTEST(control, test_commit_new_network_and_key)
{
	const uint8_t args[4] = {0, 0, 0, 3};
	uint8_t key_args[64] = {32};
	uint8_t key[ZF_BLE_KEY_SIZE];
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
	zassert_equal(ZF_COMMIT_SSID | ZF_COMMIT_PASSWORD | ZF_COMMIT_KEY, result[9]);
	zf_settings_load();
	uint8_t ssid_length = zf_settings_wifi_ssid_bytes(ssid);
	zf_settings_wifi_password(password);
	zf_settings_ble_key(key);
	zassert_equal(3, ssid_length);
	zassert_mem_equal("lab", ssid, 3);
	zassert_str_equal("lab-password", password);
	for (size_t i = 0; i < sizeof(key); ++i) {
		zassert_equal(0x5A, key[i]);
	}
}

ZTEST(control, test_commit_without_staged_values_and_after_expiry)
{
	const uint8_t args[4] = {0, 0, 0, 3};
	uint8_t flags;
	uint8_t staged_state;

	assert_result(usb(ZF_OP_SAVE, 2, args, 4, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, ZF_DETAIL_NOTHING_STAGED);
	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	expect_wifi_test_cancel();
	zf_control_tick(ZF_CREDENTIAL_STAGE_LIFETIME_MS);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(ZF_STAGED_EXPIRED, staged_state);
	assert_result(usb(ZF_OP_SAVE, 2, args, 4, ZF_CREDENTIAL_STAGE_LIFETIME_MS), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT,
		      ZF_DETAIL_EXPIRED);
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
	args[0] = 16;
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
	expect_wifi_test_start((const uint8_t *)"home", 4, "password", 0);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_wifi_test_joined(true);
	zf_control_tick(5);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(ZF_CREDENTIAL_STAGE_FLAG_PASSWORD | ZF_CREDENTIAL_STAGE_FLAG_TESTED, flags);
	expect_wifi_test_start(NULL, 4, "password", -EIO);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED, 0);
	expect_wifi_test_start(NULL, 4, "password", -EBUSY);
	assert_result(usb(ZF_OP_TEST_WIFI, 0, NULL, 0, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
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
	const uint8_t args[4] = {0, 0, 0, 3};

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	strict_wifi_test_active();
	expect_wifi_test_active(true);
	assert_result(usb(ZF_OP_SAVE, 2, args, 4, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_TEST_ACTIVE);
}

ZTEST(control, test_cancel_test_discards_stage)
{
	uint8_t flags;
	uint8_t staged_state;

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	expect_wifi_test_cancel();
	assert_result(usb(ZF_OP_CANCEL_TEST, 0, NULL, 0, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zf_control_staging_status(&flags, &staged_state);
	zassert_equal(0, flags);
	zassert_equal(0, staged_state);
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

ZTEST(control, test_ble_rejects_usb_only_opcodes)
{
	assert_result(ble(ZF_OP_STAGE_SSID, 0, NULL, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
	assert_result(ble(ZF_OP_SCAN, 0, NULL, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_CAPABILITY, 0);
	expect_led_request(0, 0);
	assert_result(ble(ZF_OP_LED, 0, NULL, 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	assert_result(ble(14, 0, NULL, 0), ZF_STATUS_UNSUPPORTED, ZF_ERROR_OPCODE, 0);
}

ZTEST(control, test_ble_proof_policy_is_owned_by_control_admission)
{
	zassert_false(zf_control_ble_proof_required(ZF_OP_LED));
	zassert_true(zf_control_ble_proof_required(ZF_OP_REBOOT));
	zassert_true(zf_control_ble_proof_required(ZF_OP_SCAN));
	zassert_true(zf_control_ble_proof_required(0));
}

ZTEST(control, test_ble_save_requires_saved_radio_mask)
{
	const uint8_t changed[5] = {80, 0, 0, ZF_WIRELESS_WIFI, 0};
	const uint8_t same[5] = {80, 0, 0, ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, 0};
	const uint8_t *result;

	assert_result(ble(ZF_OP_SAVE, 2, same, 0), ZF_STATUS_INVALID, ZF_ERROR_MALFORMED, 0);
	assert_result(ble(ZF_OP_SAVE, 0, changed, 0), ZF_STATUS_INVALID, ZF_ERROR_ARGUMENT, 0);
	expect_board_schedule_reboot(0);
	result = ble(ZF_OP_SAVE, 0, same, 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 80);
	zassert_equal(0, result[6]);
	zassert_equal(0, result[7]);
	zassert_equal(3, result[8]);
}

ZTEST(control, test_ble_busy_while_usb_staged_and_slots_are_separate)
{
	uint8_t usb_result[ZF_CONTROL_SIZE];

	stage(ZF_OP_STAGE_PASSWORD, "password", 0);
	assert_result(ble(ZF_OP_REBOOT, 1, NULL, 0), ZF_STATUS_BUSY, ZF_ERROR_BUSY, ZF_DETAIL_USB_STAGED);
	zf_control_usb_get(usb_result);
	zassert_equal(ZF_OP_STAGE_PASSWORD, usb_result[2]);
	zassert_equal(ZF_STATUS_COMPLETED, usb_result[3]);
}

ZTEST(control, test_save_reports_failed_but_keeps_committed_settings_when_reboot_fails)
{
	const uint8_t args[4] = {0, 0, 0, 3};
	char password[ZF_WIFI_PASSWORD_SIZE];

	assert_result(stage(ZF_OP_STAGE_PASSWORD, "password", 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(-EIO);
	assert_result(usb(ZF_OP_SAVE, 2, args, sizeof(args), 0), ZF_STATUS_FAILED, ZF_ERROR_FAILED,
		      ZF_DETAIL_SAVED_REBOOT_FAILED);
	/* The record is already persisted; only the reboot scheduling failed. */
	zassert_equal(1, write_calls);
	zf_settings_load();
	zf_settings_wifi_password(password);
	zassert_str_equal("password", password);
	expect_board_schedule_reboot(0);
	assert_result(usb(ZF_OP_REBOOT, 1, NULL, 0, 10), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}

ZTEST(control, test_commit_busy_while_scan_active)
{
	const uint8_t args[4] = {0, 0, 0, 3};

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
	const uint8_t args[4] = {0, 0, 0, 3};
	uint8_t clear[64] = {0};
	const uint8_t *result;

	assert_result(usb(ZF_OP_STAGE_KEY, 0, clear, sizeof(clear), 0), ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	expect_board_schedule_reboot(0);
	result = usb(ZF_OP_SAVE, 2, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	zassert_equal(ZF_COMMIT_KEY, result[9]);
	/* Clearing must not install the staged (zero-filled) key as a configured one. */
	zf_settings_load();
	zassert_false(zf_settings_ble_key_configured());
}

ZTEST(control, test_stage_accepts_maximum_length_ssid_and_password)
{
	uint8_t args[64] = {ZF_SSID_MAX_BYTES};
	const uint8_t *result;

	memset(args + 1, 'a', ZF_SSID_MAX_BYTES);
	result = usb(ZF_OP_STAGE_SSID, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
	args[0] = ZF_CREDENTIAL_STAGE_PASSWORD_MAX;
	memset(args + 1, 'p', ZF_CREDENTIAL_STAGE_PASSWORD_MAX);
	result = usb(ZF_OP_STAGE_PASSWORD, 0, args, sizeof(args), 0);
	assert_result(result, ZF_STATUS_COMPLETED, ZF_ERROR_NONE, 0);
}
