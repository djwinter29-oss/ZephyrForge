#include <zephyr/ztest.h>
#include "management/control.h"
#include "platform/settings.h"
#include "app/capabilities.h"
#include "protocol/report_codec.h"
#include "../../fakes/settings_flash_fake.h"
#include "../../fakes/settings_work_fake.h"
#include <zephyr/storage/flash_map.h>
#include "fakes.h"

#include <string.h>

static int write_calls;
static unsigned expected_scans;
static unsigned expected_reboots;

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	memset(record, 0xFF, size);
	return 0;
}

static int flash_write(const void *record, size_t size)
{
	(void)record;
	(void)size;
	++write_calls;
	return 0;
}

int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	return flash_write(record, size);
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

static void before(void *fixture)
{
	(void)fixture;
	reset_board_fakes();
	write_calls = 0;
	expected_scans = 0;
	expected_reboots = 0;
	zf_settings_load();
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(expected_reboots, zf_board_schedule_reboot_fake.call_count);
	zassert_equal(expected_scans, zf_wifi_scan_start_fake.call_count);
	zassert_equal(0, zf_wifi_scan_entry_fake.call_count);
	zassert_equal(0, zf_wifi_test_start_fake.call_count);
	zassert_equal(0, zf_wifi_test_cancel_fake.call_count);
	zassert_equal(0, zf_wifi_test_joined_fake.call_count);
}

ZTEST_SUITE(pico_w_board, NULL, NULL, before, after, NULL);

ZTEST(pico_w_board, test_w_board_advertises_wifi_and_settings_without_ble_or_led)
{
	zassert_equal(ZF_BOARD_PICO_W, ZF_BOARD_MODEL);
	zassert_equal(!IS_ENABLED(CONFIG_ZF_STORAGE) ? 0x86 :
			       IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? 0xB6 : 0x96, ZF_CAPABILITIES);
	zassert_equal(ZF_WIRELESS_WIFI, ZF_RADIO_MASK);
}

ZTEST(pico_w_board, test_w_board_admits_wifi_scans_but_rejects_key_staging)
{
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 1, ZF_OP_SCAN};
	uint8_t result[ZF_CONTROL_SIZE];

	expected_scans = 1;
	zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
	zassert_equal(1, zf_wifi_scan_start_fake.call_count);
	zf_control_usb_get(result);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	const uint8_t unsupported[] = {ZF_OP_STAGE_KEY, ZF_OP_LED};
	for (size_t i = 0; i < sizeof(unsupported); ++i) {
		payload[1]++;
		payload[2] = unsupported[i];
		zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
		zf_control_usb_get(result);
		zassert_equal(ZF_STATUS_UNSUPPORTED, result[3]);
		zassert_equal(ZF_ERROR_CAPABILITY, result[4]);
	}
	zassert_equal(0, write_calls);
}

ZTEST(pico_w_board, test_w_board_accepts_settings_save)
{
	uint8_t payload[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 1, ZF_OP_SAVE};
	uint8_t result[ZF_CONTROL_SIZE];

	expected_reboots = 1;
	zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
	zf_control_usb_get(result);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	zassert_equal(1, write_calls);
	zassert_equal(0, result[8]);
}
