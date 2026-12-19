#include <zephyr/ztest.h>
#include <zephyr/fff.h>
#include <errno.h>
#include "management/report_builder.h"
#include "protocol/report_codec.h"
#include "app/capabilities.h"
#include "app/version.h"
#include "benchmark/benchmark.h"
#include "platform/board.h"
#include "platform/led.h"
#include "app/runtime.h"
#include "platform/settings.h"
#include "storage/storage.h"
#include "management/telemetry.h"
#include "transport/usb_device.h"
#include "management/control.h"
#include "wifi/wifi.h"

DEFINE_FFF_GLOBALS;
FAKE_VOID_FUNC(zf_board_identity_snapshot, zf_identity_t *);
FAKE_VOID_FUNC(zf_board_config_snapshot, zf_config_t *);
FAKE_VOID_FUNC(zf_board_memory_snapshot, zf_memory_inventory_t *);
FAKE_VOID_FUNC(zf_app_lock);
FAKE_VOID_FUNC(zf_app_unlock);
FAKE_VALUE_FUNC(int, zf_settings_read_wifi, uint8_t *, uint8_t *, char *, uint8_t *);
FAKE_VALUE_FUNC(int, zf_settings_read_ble_key, uint8_t *, uint8_t *);
FAKE_VOID_FUNC(zf_led_status, uint8_t *, bool *);
FAKE_VALUE_FUNC(bool, zf_usb_device_configured);
FAKE_VOID_FUNC(zf_telemetry_report, uint8_t, bool, bool, uint8_t, uint8_t *);
FAKE_VALUE_FUNC(int, zf_control_staging_status, uint8_t *, uint8_t *);
FAKE_VALUE_FUNC(int, zf_wifi_status, zf_wireless_t *, bool *);
#if IS_ENABLED(CONFIG_ZF_STORAGE)
FAKE_VOID_FUNC(zf_storage_report, uint8_t, uint8_t *);
static bool msc_available;
bool zf_storage_msc_available(void)
{
	return msc_available;
}
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
FAKE_VOID_FUNC(zf_benchmark_report, uint8_t, uint8_t *);
#endif

static bool ble_failed;
static unsigned expected_calls;
static zf_identity_t hardware_identity;
static zf_config_t hardware_config;
static zf_wireless_t wifi_status;
static uint8_t settings_ssid_length;
static uint8_t settings_key_length;

static int copy_wifi_settings(uint8_t *ssid, uint8_t *ssid_length, char *password, uint8_t *password_length)
{
	ARG_UNUSED(ssid);
	ARG_UNUSED(password_length);
	zassert_is_null(password, "reports must not request stored passwords");
	if (ssid_length) {
		*ssid_length = settings_ssid_length;
	}
	return 0;
}

static int copy_ble_settings(uint8_t *key, uint8_t *key_length)
{
	zassert_is_null(key, "reports must not request stored keys");
	if (key_length) {
		*key_length = settings_key_length;
	}
	return 0;
}

static void copy_identity(zf_identity_t *out)
{
	*out = hardware_identity;
}

static void copy_config(zf_config_t *out)
{
	*out = hardware_config;
}

static int copy_wifi(zf_wireless_t *out, bool *configured)
{
	*out = wifi_status;
	*configured = true;
	return 0;
}

static void led_status(uint8_t *colour, bool *available)
{
	*colour = 4;
	*available = true;
}

uint8_t zf_ble_gatt_state(void)
{
	return ZF_BLE_ADVERTISING;
}

bool zf_ble_gatt_failed(void)
{
	return ble_failed;
}

static void before(void *fixture)
{
	(void)fixture;
	RESET_FAKE(zf_board_identity_snapshot);
	RESET_FAKE(zf_board_config_snapshot);
	RESET_FAKE(zf_board_memory_snapshot);
	RESET_FAKE(zf_app_lock);
	RESET_FAKE(zf_app_unlock);
	RESET_FAKE(zf_settings_read_wifi);
	RESET_FAKE(zf_settings_read_ble_key);
	settings_ssid_length = 0;
	settings_key_length = 0;
	zf_settings_read_wifi_fake.custom_fake = copy_wifi_settings;
	zf_settings_read_ble_key_fake.custom_fake = copy_ble_settings;
	RESET_FAKE(zf_led_status);
	RESET_FAKE(zf_usb_device_configured);
	RESET_FAKE(zf_telemetry_report);
	RESET_FAKE(zf_control_staging_status);
	RESET_FAKE(zf_wifi_status);
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	RESET_FAKE(zf_storage_report);
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	RESET_FAKE(zf_benchmark_report);
#endif
	FFF_RESET_HISTORY();
	expected_calls = 0;
	ble_failed = false;
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	msc_available = IS_ENABLED(CONFIG_ZF_USB_MSC);
#endif
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(expected_calls, fff.call_history_idx);
}

ZTEST_SUITE(report_builder, NULL, NULL, before, after, NULL);

ZTEST(report_builder, test_report_builder_dispatches_shared_and_transport_independent_payloads)
{
	uint8_t out[ZF_CONTROL_SIZE];

	expected_calls = 15 + IS_ENABLED(CONFIG_ZF_STORAGE) + IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK);
	zassert_equal(ZF_IDENTITY_SIZE, zf_management_report_build(ZF_REPORT_IDENTITY, 0, out));
	zassert_equal(1, zf_board_identity_snapshot_fake.call_count);
	zassert_equal(ZF_CONFIG_SIZE, zf_management_report_build(ZF_REPORT_CONFIG, 0, out));
	zassert_equal(1, zf_board_config_snapshot_fake.call_count);
	zassert_equal(1, zf_settings_read_wifi_fake.call_count);
	zassert_equal(1, zf_settings_read_ble_key_fake.call_count);
	zassert_equal(ZF_MEMORY_SIZE, zf_management_report_build(ZF_REPORT_MEMORY, 0, out));
	zassert_equal(1, zf_board_memory_snapshot_fake.call_count);

	zf_usb_device_configured_fake.return_val = true;
	zf_led_status_fake.custom_fake = led_status;
	zassert_equal(ZF_TELEMETRY_SIZE, zf_management_report_build(ZF_REPORT_TELEMETRY, 7, out));
	zassert_equal(1, zf_led_status_fake.call_count);
	zassert_equal(1, zf_usb_device_configured_fake.call_count);
	zassert_equal(1, zf_telemetry_report_fake.call_count);
	zassert_equal(7, zf_telemetry_report_fake.arg0_val);
	zassert_true(zf_telemetry_report_fake.arg1_val);
	zassert_true(zf_telemetry_report_fake.arg2_val);
	zassert_equal(4, zf_telemetry_report_fake.arg3_val);
	zassert_equal_ptr(out, zf_telemetry_report_fake.arg4_val);

	zassert_equal(ZF_STORAGE_SIZE, zf_management_report_build(ZF_REPORT_STORAGE, 8, out));
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	zassert_equal(1, zf_storage_report_fake.call_count);
	zassert_equal(8, zf_storage_report_fake.arg0_val);
	zassert_equal_ptr(out, zf_storage_report_fake.arg1_val);
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	zassert_equal(ZF_BENCHMARK_SIZE, zf_management_report_build(ZF_REPORT_BENCHMARK, 9, out));
	zassert_equal(1, zf_benchmark_report_fake.call_count);
	zassert_equal(9, zf_benchmark_report_fake.arg0_val);
	zassert_equal_ptr(out, zf_benchmark_report_fake.arg1_val);
#else
	zassert_equal(0, zf_management_report_build(ZF_REPORT_BENCHMARK, 9, out));
#endif
	zassert_equal(ZF_WIRELESS_SIZE, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_equal(1, zf_wifi_status_fake.call_count);
	zassert_equal(1, zf_control_staging_status_fake.call_count);
	zassert_equal(1, zf_settings_read_wifi_fake.call_count);
	zassert_equal(2, zf_settings_read_ble_key_fake.call_count);
	zassert_equal(2, zf_app_lock_fake.call_count);
	zassert_equal(2, zf_app_unlock_fake.call_count);

	zassert_equal(0, zf_management_report_build(ZF_REPORT_CONTROL, 0, out));
	zassert_equal(0, zf_management_report_build(0xFF, 0, out));
}

ZTEST(report_builder, test_identity_assembly_preserves_hardware_facts_and_supplies_the_build_version)
{
	zf_identity_t hardware = {
		.uid = {1, 2, 3, 4, 5, 6, 7, 8},
		.firmware = {99, 99, 99},
		.ram_total_bytes = 524288,
		.ram_reserved_bytes = 123456,
	};
	uint8_t out[ZF_IDENTITY_SIZE];
	uint8_t expected[ZF_IDENTITY_SIZE];

	expected_calls = 1;
	hardware_identity = hardware;
	zf_board_identity_snapshot_fake.custom_fake = copy_identity;
	zassert_equal(sizeof(out), zf_management_report_build(ZF_REPORT_IDENTITY, 0, out));
	zassert_equal(1, zf_board_identity_snapshot_fake.call_count);
	hardware.firmware[0] = ZEPHYRFORGE_VERSION_MAJOR;
	hardware.firmware[1] = ZEPHYRFORGE_VERSION_MINOR;
	hardware.firmware[2] = ZEPHYRFORGE_VERSION_PATCH;
	hardware.mcu = ZF_MCU;
	hardware.board_model = ZF_BOARD_MODEL;
	hardware.capabilities = ZF_CAPABILITIES;
	zf_report_encode_identity(&hardware, expected);
	zassert_mem_equal(expected, out, sizeof(out));
}

ZTEST(report_builder, test_configuration_assembly_merges_saved_policy_with_board_pins)
{
	zf_config_t hardware = {
		.monitor_uart_index = 1,
		.monitor_uart_tx_gpio = 17,
		.monitor_uart_rx_gpio = 18,
		.storage_gpios = {1, 2, 3, 4, 5, 6},
		.card_detect_available = true,
		.card_detect_gpio = 7,
		.msc_supported = true,
	};
	uint8_t out[ZF_CONFIG_SIZE];
	uint8_t expected[ZF_CONFIG_SIZE];

	expected_calls = 5;
	hardware_config = hardware;
	zf_board_config_snapshot_fake.custom_fake = copy_config;
	settings_ssid_length = 1;
	settings_key_length = 1;
	zassert_equal(sizeof(out), zf_management_report_build(ZF_REPORT_CONFIG, 0, out));
	zassert_equal(1, zf_board_config_snapshot_fake.call_count);
	zassert_equal(1, zf_settings_read_wifi_fake.call_count);
	zassert_equal(1, zf_settings_read_ble_key_fake.call_count);
	zassert_equal(1, zf_app_lock_fake.call_count);
	zassert_equal(1, zf_app_unlock_fake.call_count);
	zassert_equal((fff_function_t)zf_app_lock, fff.call_history[1]);
	zassert_equal((fff_function_t)zf_app_unlock, fff.call_history[4]);
	hardware.stored_radios = 3 & ZF_RADIO_MASK;
	hardware.msc_supported = IS_ENABLED(CONFIG_ZF_STORAGE) && IS_ENABLED(CONFIG_ZF_USB_MSC);
	zf_report_encode_config(&hardware, expected);
	zassert_mem_equal(expected, out, sizeof(out));
}

#if IS_ENABLED(CONFIG_ZF_STORAGE) && IS_ENABLED(CONFIG_ZF_USB_MSC)
ZTEST(report_builder, test_msc_registration_failure_clears_both_advertisements)
{
	uint8_t identity[ZF_IDENTITY_SIZE];
	uint8_t config[ZF_CONFIG_SIZE];

	expected_calls = 6;
	hardware_config.msc_supported = true;
	zf_board_config_snapshot_fake.custom_fake = copy_config;
	msc_available = false;
	zf_management_report_build(ZF_REPORT_IDENTITY, 0, identity);
	zf_management_report_build(ZF_REPORT_CONFIG, 0, config);
	zassert_equal(0, identity[17] & ZF_CAP_MSC);
	zassert_equal(0, config[13] & 0x40);

	msc_available = true;
	expected_calls += 6;
	zf_management_report_build(ZF_REPORT_IDENTITY, 0, identity);
	zf_management_report_build(ZF_REPORT_CONFIG, 0, config);
	zassert_not_equal(0, identity[17] & ZF_CAP_MSC);
	zassert_not_equal(0, config[13] & 0x40);
}
#endif

ZTEST(report_builder, test_report_size_matches_supported_payloads_and_rejects_unknown_ids)
{
	zassert_equal(ZF_IDENTITY_SIZE, zf_management_report_size(ZF_REPORT_IDENTITY));
	zassert_equal(ZF_MANAGEMENT_REPORT_FEATURE, zf_management_report_type(ZF_REPORT_IDENTITY));
	zassert_equal(ZF_CONFIG_SIZE, zf_management_report_size(ZF_REPORT_CONFIG));
	zassert_equal(ZF_MANAGEMENT_REPORT_FEATURE, zf_management_report_type(ZF_REPORT_CONFIG));
	zassert_equal(ZF_MEMORY_SIZE, zf_management_report_size(ZF_REPORT_MEMORY));
	zassert_equal(ZF_MANAGEMENT_REPORT_FEATURE, zf_management_report_type(ZF_REPORT_MEMORY));
	zassert_equal(0, zf_management_report_size(14));
	zassert_equal(ZF_MANAGEMENT_REPORT_UNSUPPORTED, zf_management_report_type(14));
	zassert_equal(ZF_TELEMETRY_SIZE, zf_management_report_size(ZF_REPORT_TELEMETRY));
	zassert_equal(ZF_MANAGEMENT_REPORT_INPUT, zf_management_report_type(ZF_REPORT_TELEMETRY));
	zassert_equal(ZF_STORAGE_SIZE, zf_management_report_size(ZF_REPORT_STORAGE));
	zassert_equal(ZF_MANAGEMENT_REPORT_INPUT, zf_management_report_type(ZF_REPORT_STORAGE));
	zassert_equal(IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? ZF_BENCHMARK_SIZE : 0,
				 zf_management_report_size(ZF_REPORT_BENCHMARK));
	zassert_equal(IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? ZF_MANAGEMENT_REPORT_INPUT :
			  ZF_MANAGEMENT_REPORT_UNSUPPORTED, zf_management_report_type(ZF_REPORT_BENCHMARK));
	zassert_equal(ZF_WIRELESS_SIZE, zf_management_report_size(ZF_REPORT_WIRELESS));
	zassert_equal(ZF_MANAGEMENT_REPORT_FEATURE, zf_management_report_type(ZF_REPORT_WIRELESS));
	zassert_equal(ZF_CONTROL_SIZE, zf_management_report_size(ZF_REPORT_CONTROL));
	zassert_equal(ZF_MANAGEMENT_REPORT_FEATURE, zf_management_report_type(ZF_REPORT_CONTROL));
	zassert_equal(0, zf_management_report_size(0xFF));
	zassert_equal(ZF_MANAGEMENT_REPORT_UNSUPPORTED, zf_management_report_type(0xFF));
}

ZTEST(report_builder, test_identity_advertises_only_modules_built_into_the_image)
{
	uint8_t expected = 0x97 | (IS_ENABLED(CONFIG_ZF_USB_MSC) ? ZF_CAP_MSC : 0u);
	uint8_t out[ZF_IDENTITY_SIZE];

#if !IS_ENABLED(CONFIG_ZF_STORAGE)
	expected = 0x87 | (IS_ENABLED(CONFIG_ZF_USB_MSC) ? ZF_CAP_MSC : 0u);
#elif IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	expected = 0xB7 | (IS_ENABLED(CONFIG_ZF_USB_MSC) ? ZF_CAP_MSC : 0u);
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE) && IS_ENABLED(CONFIG_SPI_SDHC)
	expected = (expected & ~ZF_CAP_SDMMC) | ZF_CAP_SPI;
#endif
	expected_calls = 1;
	zf_management_report_build(ZF_REPORT_IDENTITY, 0, out);
	zassert_equal(1, zf_board_identity_snapshot_fake.call_count);
	zassert_equal(ZF_MCU_ESP32S3, out[14]);
	zassert_equal(ZF_BOARD_DEVKITC, out[15]);
	zassert_equal(expected, out[17]);
}

ZTEST(report_builder, test_wireless_report_lets_wifi_override_detail_and_reports_saved_network)
{
	uint8_t out[ZF_WIRELESS_SIZE];
	zf_wireless_t wifi = {.wifi_state = 6, .detail = 5, .ble_state = ZF_BLE_ADVERTISING, .ssid_length = 1};

	wifi.ssid[0] = 'x';
	ble_failed = true;
	expected_calls = 5;
	wifi_status = wifi;
	zf_wifi_status_fake.custom_fake = copy_wifi;

	zassert_equal(ZF_WIRELESS_SIZE, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_equal(6, out[1]);
	zassert_equal(5, out[2]);
	zassert_equal(ZF_BLE_ADVERTISING, out[3]);
	zassert_equal(0x01u, out[4]);
	zassert_equal(1, out[9]);
	zassert_equal('x', out[10]);
	zassert_equal(1, zf_app_lock_fake.call_count);
	zassert_equal(1, zf_wifi_status_fake.call_count);
	zassert_equal(1, zf_control_staging_status_fake.call_count);
	zassert_equal(1, zf_settings_read_ble_key_fake.call_count);
	zassert_equal(1, zf_app_unlock_fake.call_count);
	zassert_equal((fff_function_t)zf_app_lock, fff.call_history[0]);
	zassert_equal((fff_function_t)zf_app_unlock, fff.call_history[4]);
}

ZTEST(report_builder, test_settings_contention_does_not_emit_empty_reports)
{
	uint8_t out[ZF_CONTROL_SIZE];
	uint8_t unchanged[sizeof(out)];

	memset(out, 0xA5, sizeof(out));
	memset(unchanged, 0xA5, sizeof(unchanged));
	zf_settings_read_wifi_fake.custom_fake = NULL;
	zf_settings_read_wifi_fake.return_val = -EBUSY;
	expected_calls = 4;
	zassert_equal(0, zf_management_report_build(ZF_REPORT_CONFIG, 0, out));
	zassert_mem_equal(unchanged, out, sizeof(out));
	zf_settings_read_wifi_fake.custom_fake = copy_wifi_settings;
	zf_settings_read_ble_key_fake.custom_fake = NULL;
	zf_settings_read_ble_key_fake.return_val = -EBUSY;
	expected_calls += 5;
	zassert_equal(0, zf_management_report_build(ZF_REPORT_CONFIG, 0, out));
	zassert_mem_equal(unchanged, out, sizeof(out));
	expected_calls += 3;
	zassert_equal(0, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_mem_equal(unchanged, out, sizeof(out));
	zf_settings_read_ble_key_fake.custom_fake = copy_ble_settings;
	zf_wifi_status_fake.return_val = -EBUSY;
	expected_calls += 4;
	zassert_equal(0, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_mem_equal(unchanged, out, sizeof(out));
	zf_wifi_status_fake.return_val = 0;
	zf_control_staging_status_fake.return_val = -EBUSY;
	expected_calls += 5;
	zassert_equal(0, zf_management_report_build(ZF_REPORT_WIRELESS, 0, out));
	zassert_mem_equal(unchanged, out, sizeof(out));
}
