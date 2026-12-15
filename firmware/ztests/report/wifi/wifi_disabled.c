#include <zephyr/ztest.h>
#include <zephyr/fff.h>
#include "app/runtime.h"
#include "protocol/report_codec.h"
#include "transport/ble_gatt.h"
#include "wifi/wifi.h"
#include "management/report_builder.h"
#include "benchmark/benchmark.h"
#include "platform/board.h"
#include "platform/led.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "management/telemetry.h"
#include "transport/usb_device.h"
#include "management/control.h"

#include <errno.h>
#include <string.h>

DEFINE_FFF_GLOBALS;
FAKE_VOID_FUNC(zf_board_identity_snapshot, zf_identity_t *);
FAKE_VOID_FUNC(zf_board_config_snapshot, zf_config_t *);
FAKE_VOID_FUNC(zf_board_memory_snapshot, zf_memory_inventory_t *);
FAKE_VALUE_FUNC(zf_sysclk_profile_t, zf_settings_sysclk);
FAKE_VALUE_FUNC(zf_settings_source_t, zf_settings_boot_source);
FAKE_VALUE_FUNC(uint8_t, zf_settings_radios);
FAKE_VALUE_FUNC(bool, zf_settings_ble_key_configured);
FAKE_VOID_FUNC(zf_led_status, uint8_t *, bool *);
FAKE_VALUE_FUNC(bool, zf_usb_device_configured);
FAKE_VOID_FUNC(zf_telemetry_report, uint8_t, bool, bool, uint8_t, uint8_t *);
FAKE_VOID_FUNC(zf_control_staging_status, uint8_t *, uint8_t *);
FAKE_VOID_FUNC(zf_storage_report, uint8_t, uint8_t *);
FAKE_VALUE_FUNC(bool, zf_storage_msc_available);
FAKE_VOID_FUNC(zf_benchmark_report, uint8_t, uint8_t *);

static uint8_t ble_state;
static bool ble_failed;
static bool locked;
static uint8_t saved_ssid[ZF_SSID_MAX_BYTES];
static uint8_t saved_ssid_length;
static unsigned ssid_calls;
static unsigned expected_calls;
static uint8_t stage_flags;
static uint8_t staged_state;

uint8_t zf_settings_wifi_ssid_bytes(uint8_t ssid[ZF_SSID_MAX_BYTES])
{
	zassert_true(locked);
	++ssid_calls;
	memcpy(ssid, saved_ssid, saved_ssid_length);
	return saved_ssid_length;
}

static void stage_status(uint8_t *flags, uint8_t *state)
{
	*flags = stage_flags;
	*state = staged_state;
}

static void before(void *fixture)
{
	(void)fixture;
	RESET_FAKE(zf_board_identity_snapshot);
	RESET_FAKE(zf_board_config_snapshot);
	RESET_FAKE(zf_board_memory_snapshot);
	RESET_FAKE(zf_settings_sysclk);
	RESET_FAKE(zf_settings_boot_source);
	RESET_FAKE(zf_settings_radios);
	RESET_FAKE(zf_settings_ble_key_configured);
	RESET_FAKE(zf_led_status);
	RESET_FAKE(zf_usb_device_configured);
	RESET_FAKE(zf_telemetry_report);
	RESET_FAKE(zf_control_staging_status);
	RESET_FAKE(zf_storage_report);
	RESET_FAKE(zf_storage_msc_available);
	RESET_FAKE(zf_benchmark_report);
	FFF_RESET_HISTORY();
	ble_state = ZF_BLE_OFF;
	ble_failed = false;
	locked = false;
	saved_ssid_length = 0;
	ssid_calls = 0;
	expected_calls = 0;
	stage_flags = 0;
	staged_state = 0;
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_false(locked);
	zassert_equal(expected_calls, fff.call_history_idx);
	zassert_equal(expected_calls ? 1 : 0, ssid_calls);
}

ZTEST_SUITE(wifi_disabled, NULL, NULL, before, after, NULL);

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

uint8_t zf_ble_gatt_state(void)
{
	zassert_true(locked);
	return ble_state;
}

bool zf_ble_gatt_failed(void)
{
	zassert_true(locked);
	return ble_failed;
}

ZTEST(wifi_disabled, test_disabled_wifi_refuses_driver_operations)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES] = {0};
	uint8_t length = 0;
	int8_t rssi = 0;
	uint8_t security = 0;

	zassert_equal(-ENOTSUP, zf_wifi_test_start(ssid, 0, ""));
	zassert_equal(-ENOTSUP, zf_wifi_scan_start());
	zassert_equal(-ENOTSUP, zf_wifi_scan_entry(1, 0, ssid, &length, &rssi, &security));
	zassert_false(zf_wifi_test_active());
	zassert_false(zf_wifi_scan_active());
}

ZTEST(wifi_disabled, test_disabled_wifi_report_preserves_ble_and_staged_key_state)
{
	uint8_t out[ZF_WIRELESS_SIZE];
	uint8_t flags = 0x40u;
	uint8_t staged = 0x04u;
	uint8_t ssid[] = {'h', 'o', 'm', 'e'};

	ble_state = ZF_BLE_CONNECTED;
	expected_calls = 2;
	memcpy(saved_ssid, ssid, sizeof(ssid));
	saved_ssid_length = sizeof(ssid);
	stage_flags = flags;
	staged_state = staged;
	zf_control_staging_status_fake.custom_fake = stage_status;
	zf_settings_ble_key_configured_fake.return_val = true;

	zassert_equal(ZF_WIRELESS_SIZE, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_equal(0, out[1]);
	zassert_equal(0, out[2]);
	zassert_equal(ZF_BLE_CONNECTED, out[3]);
	zassert_equal(0x43u, out[4]);
	for (size_t i = 5; i < 9; ++i) {
		zassert_equal(0, out[i]);
	}
	zassert_equal(sizeof(ssid), out[9]);
	zassert_mem_equal(ssid, out + 10, sizeof(ssid));
	for (size_t i = 42; i < 47; ++i) {
		zassert_equal(0, out[i]);
	}
	zassert_equal(staged, out[47]);
	zassert_equal(1, zf_control_staging_status_fake.call_count);
	zassert_equal(1, zf_settings_ble_key_configured_fake.call_count);
}

ZTEST(wifi_disabled, test_disabled_wifi_report_does_not_hide_ble_start_failure)
{
	uint8_t out[ZF_WIRELESS_SIZE];

	ble_failed = true;
	expected_calls = 2;

	zassert_equal(ZF_WIRELESS_SIZE, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_equal(0, out[1]);
	zassert_equal(1, out[2]);
	zassert_equal(ZF_BLE_OFF, out[3]);
	zassert_equal(0, out[4]);
	zassert_equal(1, zf_control_staging_status_fake.call_count);
	zassert_equal(1, zf_settings_ble_key_configured_fake.call_count);
}
