#include <zephyr/ztest.h>
#include "management/control.h"
#include "settings/settings.h"
#include "app/capabilities.h"
#include "protocol/report_codec.h"
#include "management/credential_stage.h"
#include "settings/settings_flash.h"
#include "fakes.h"

#include <string.h>

static int write_calls;
static unsigned expected_scans;

int zf_settings_flash_read(uint8_t *record, size_t size)
{
	memset(record, 0xFF, size);
	return 0;
}

int zf_settings_flash_write(const uint8_t *record, size_t size)
{
	(void)record;
	(void)size;
	++write_calls;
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

static void before(void *fixture)
{
	(void)fixture;
	reset_board_fakes();
	write_calls = 0;
	expected_scans = 0;
	zf_settings_load();
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(0, zf_board_schedule_reboot_fake.call_count);
	zassert_equal(expected_scans, zf_wifi_scan_start_fake.call_count);
	zassert_equal(0, zf_wifi_scan_entry_fake.call_count);
	zassert_equal(0, zf_wifi_test_start_fake.call_count);
	zassert_equal(0, zf_wifi_test_cancel_fake.call_count);
	zassert_equal(0, zf_wifi_test_joined_fake.call_count);
}

ZTEST_SUITE(pico_w_board, NULL, NULL, before, after, NULL);

ZTEST(pico_w_board, test_w_board_advertises_wifi_without_ble_led_or_settings_save)
{
	zassert_equal(ZF_BOARD_PICO_W, ZF_BOARD_MODEL);
	zassert_equal(!IS_ENABLED(CONFIG_ZF_STORAGE) ? 0x82 :
			       IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? 0xB2 : 0x92, ZF_CAPABILITIES);
	zassert_equal(ZF_WIRELESS_WIFI, ZF_RADIO_MASK);
}

ZTEST(pico_w_board, test_w_board_admits_wifi_scans_but_rejects_key_staging_and_flash_save)
{
	uint8_t payload[ZF_CONTROL_SIZE] = {1, 1, ZF_OP_SCAN};
	uint8_t result[ZF_CONTROL_SIZE];

	expected_scans = 1;
	zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
	zassert_equal(1, zf_wifi_scan_start_fake.call_count);
	zf_control_usb_get(result);
	zassert_equal(ZF_STATUS_COMPLETED, result[3]);
	const uint8_t unsupported[] = {ZF_OP_STAGE_KEY, ZF_OP_SAVE, ZF_OP_LED};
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
