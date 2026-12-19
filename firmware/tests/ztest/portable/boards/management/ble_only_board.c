#include <zephyr/ztest.h>
#include "management/control.h"
#include "platform/settings.h"
#include "protocol/report_codec.h"
#include "../../fakes/settings_flash_fake.h"
#include "../../fakes/settings_work_fake.h"
#include <zephyr/storage/flash_map.h>
#include "fakes.h"

#include <string.h>

static uint8_t flash_record[ZF_SETTINGS_RECORD_SIZE];
static unsigned expected_reboots;

/* Built with settings and the BLE-only radio override, ZF_RADIO_MASK=2u. Wi-Fi radio operations
 * are refused at capability admission; settings discard is independent of radio support. */

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	memcpy(record, flash_record, size);
	return 0;
}

static int flash_write(const void *record, size_t size)
{
	zassert_true(size >= sizeof(flash_record));
	memcpy(flash_record, record, sizeof(flash_record));
	return 0;
}

void zf_app_lock(void)
{
}

void zf_app_unlock(void)
{
}

void zf_app_wakeup(void)
{
}

int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	return flash_write(record, size);
}

static void before(void *fixture)
{
	(void)fixture;
	reset_board_fakes();
	expected_reboots = 0;
	memset(flash_record, 0xFF, sizeof(flash_record));
	zf_settings_load();
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(expected_reboots, zf_board_schedule_reboot_fake.call_count);
}

ZTEST_SUITE(ble_only_board, NULL, NULL, before, after, NULL);

static const uint8_t *usb(uint8_t opcode, const uint8_t *args, size_t args_size)
{
	static uint8_t result[ZF_CONTROL_SIZE];
	static uint8_t transaction;
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, ++transaction, opcode, 0};

	if (args_size) {
		memcpy(payload + 4, args, args_size);
	}
	zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
	zf_control_usb_get(result);
	return result;
}

ZTEST(ble_only_board, test_wifi_radio_opcodes_are_unsupported_on_ble_only_mask)
{
	static const uint8_t opcodes[] = {ZF_OP_STAGE_SSID, ZF_OP_STAGE_PASSWORD, ZF_OP_TEST_WIFI,
					  ZF_OP_SCAN, ZF_OP_SCAN_ENTRY};
	uint8_t args[64] = {4, 'h', 'o', 'm', 'e'};

	for (size_t i = 0; i < sizeof(opcodes); ++i) {
		const uint8_t *result = usb(opcodes[i], args, sizeof(args));

		zassert_equal(opcodes[i], result[2], "opcode echo");
		zassert_equal(ZF_STATUS_UNSUPPORTED, result[3], "opcode %u", opcodes[i]);
		zassert_equal(ZF_ERROR_CAPABILITY, result[4], "opcode %u", opcodes[i]);
	}
}

ZTEST(ble_only_board, test_stage_key_remains_admissible_on_ble_only_mask)
{
	uint8_t key_args[64] = {32};
	const uint8_t *result;

	memset(key_args + 1, 0x5A, 32);
	result = usb(ZF_OP_STAGE_KEY, key_args, sizeof(key_args));
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
}

ZTEST(ble_only_board, test_save_rejects_enabling_a_radio_omitted_from_the_image)
{
	const uint8_t args[4] = {0, 0, 0, ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE};
	const uint8_t *result = usb(ZF_OP_SAVE, args, sizeof(args));

	zassert_equal(ZF_STATUS_INVALID, result[3]);
	zassert_equal(ZF_ERROR_ARGUMENT, result[4]);
}

ZTEST(ble_only_board, test_usb_save_preserves_credentials_for_omitted_radio)
{
	const uint8_t args[4] = {0};
	const uint8_t *result;
	uint8_t length;

	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	expected_reboots = 1;
	result = usb(ZF_OP_SAVE, args, sizeof(args));
	zassert_equal(1, zf_board_schedule_reboot_fake.call_count);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	zassert_equal(0, result[8]);
	zassert_ok(zf_settings_load());
	zassert_ok(zf_settings_read_wifi(NULL, &length, NULL, NULL));
	zassert_equal(4, length);
}

ZTEST(ble_only_board, test_usb_save_reports_configured_bluetooth_only)
{
	const uint8_t args[4] = {0};
	const uint8_t *result;

	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	zassert_ok(zf_settings_set_ble_key((const uint8_t *)"key", 3));
	expected_reboots = 1;
	result = usb(ZF_OP_SAVE, args, sizeof(args));
	zassert_equal(1, zf_board_schedule_reboot_fake.call_count);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	zassert_equal(ZF_WIRELESS_BLE, result[8]);
}
