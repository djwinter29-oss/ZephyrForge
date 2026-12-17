#include "control_fakes.h"

#include <zephyr/fff.h>
#include <zephyr/ztest.h>
#include "benchmark/benchmark.h"
#include "platform/board.h"
#include "platform/led.h"
#include "storage/storage.h"
#include "wifi/wifi.h"

#include <string.h>

DEFINE_FFF_GLOBALS;
int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length)
{
	uint8_t current[ZF_SSID_MAX_BYTES];
	uint8_t current_length;
	int err;

	if (length > ZF_SSID_MAX_BYTES || (!ssid && length)) {
		return -EINVAL;
	}
	err = zf_settings_read_wifi(current, &current_length, NULL, NULL);
	if (err) {
		return err;
	}
	if (!length) {
		return zf_settings_clear_wifi();
	}
	if (length == current_length && memcmp(ssid, current, length) == 0) {
		return 0;
	}
	return zf_settings_write_wifi(ssid, length, NULL, 0);
}

int zf_wifi_set_password(const uint8_t *password, uint8_t length)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);

	if (err) {
		return err;
	}
	return zf_settings_write_wifi(ssid, ssid_length, password, length);
}

DEFINE_FAKE_VOID_FUNC(zf_wifi_settings_complete, int);
FAKE_VALUE_FUNC(int, zf_board_schedule_reboot);
FAKE_VALUE_FUNC(int, zf_led_request, uint8_t);
FAKE_VALUE_FUNC(bool, zf_wifi_test_active);
FAKE_VALUE_FUNC(bool, zf_wifi_scan_active);
FAKE_VALUE_FUNC(bool, zf_wifi_test_joined);
FAKE_VALUE_FUNC(int, zf_wifi_test_start, const uint8_t *, uint8_t, const char *);
FAKE_VOID_FUNC(zf_wifi_test_cancel);
FAKE_VALUE_FUNC(int, zf_wifi_scan_start);
FAKE_VALUE_FUNC(int, zf_wifi_scan_entry, uint16_t, uint8_t, uint8_t *, uint8_t *, int8_t *, uint8_t *);
#if IS_ENABLED(CONFIG_ZF_STORAGE)
FAKE_VALUE_FUNC(bool, zf_storage_in_use);
FAKE_VALUE_FUNC(int, zf_storage_request, bool, uint8_t);

bool zf_storage_msc_available(void)
{
	return IS_ENABLED(CONFIG_ZF_USB_MSC);
}
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
FAKE_VALUE_FUNC(int, zf_benchmark_request, bool, uint32_t);
#endif

static unsigned reboot_expected;
static unsigned led_expected;
static unsigned joined_expected;
static unsigned test_start_expected;
static unsigned cancel_expected;
static unsigned scan_start_expected;
static unsigned scan_entry_expected;
static uint8_t led_colour;
static uint8_t test_length;
static const char *test_password;
static uint8_t scan_ssid[ZF_SSID_MAX_BYTES];
static size_t scan_ssid_size;
static const uint8_t *scan_length;
static const int8_t *scan_rssi;
static const uint8_t *scan_security;
#if IS_ENABLED(CONFIG_ZF_STORAGE)
static unsigned storage_request_expected;
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
static unsigned benchmark_expected;
static bool benchmark_start;
static uint32_t benchmark_size;
#endif

/** Expected return values for one normally ignored activity query. */
struct bool_expectations {
	bool strict; /**< Reject unplanned calls after expectations are enabled. */
	bool values[8]; /**< Return values in call order. */
	size_t count; /**< Number of planned calls. */
	size_t consumed; /**< Number of completed calls. */
};

static struct bool_expectations test_active;
static struct bool_expectations scan_active;
#if IS_ENABLED(CONFIG_ZF_STORAGE)
static struct bool_expectations storage_busy;
#endif

static bool next_bool(struct bool_expectations *expectations)
{
	if (!expectations->strict) {
		return false;
	}
	zassert_true(expectations->consumed < expectations->count, "Unexpected activity query");
	return expectations->values[expectations->consumed++];
}

static void expect_bool(struct bool_expectations *expectations, bool value)
{
	expectations->strict = true;
	zassert_true(expectations->count < ARRAY_SIZE(expectations->values));
	expectations->values[expectations->count++] = value;
}

static bool fake_test_active(void)
{
	return next_bool(&test_active);
}

static bool fake_scan_active(void)
{
	return next_bool(&scan_active);
}

#if IS_ENABLED(CONFIG_ZF_STORAGE)
static bool fake_storage_in_use(void)
{
	return next_bool(&storage_busy);
}
#endif

static int fake_led(uint8_t colour)
{
	zassert_equal(led_expected, zf_led_request_fake.call_count);
	zassert_equal(colour, led_colour);
	return zf_led_request_fake.return_val;
}

#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
static int fake_benchmark(bool start, uint32_t size)
{
	zassert_equal(benchmark_expected, zf_benchmark_request_fake.call_count);
	zassert_equal(start, benchmark_start);
	zassert_equal(size, benchmark_size);
	return zf_benchmark_request_fake.return_val;
}
#endif

static int fake_test_start(const uint8_t *ssid, uint8_t length, const char *password)
{
	(void)ssid;
	zassert_equal(test_start_expected, zf_wifi_test_start_fake.call_count);
	zassert_equal(length, test_length);
	zassert_str_equal(password, test_password);
	return zf_wifi_test_start_fake.return_val;
}

static int fake_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *length,
			   int8_t *rssi, uint8_t *security)
{
	(void)generation;
	(void)index;
	zassert_equal(scan_entry_expected, zf_wifi_scan_entry_fake.call_count);
	if (scan_ssid_size != 0) {
		memcpy(ssid, scan_ssid, scan_ssid_size);
	}
	if (scan_length != NULL) {
		*length = *scan_length;
	}
	if (scan_rssi != NULL) {
		*rssi = *scan_rssi;
	}
	if (scan_security != NULL) {
		*security = *scan_security;
	}
	return zf_wifi_scan_entry_fake.return_val;
}

void reset_control_fakes(void)
{
	RESET_FAKE(zf_board_schedule_reboot);
	RESET_FAKE(zf_wifi_settings_complete);
	RESET_FAKE(zf_led_request);
	RESET_FAKE(zf_wifi_test_active);
	RESET_FAKE(zf_wifi_scan_active);
	RESET_FAKE(zf_wifi_test_joined);
	RESET_FAKE(zf_wifi_test_start);
	RESET_FAKE(zf_wifi_test_cancel);
	RESET_FAKE(zf_wifi_scan_start);
	RESET_FAKE(zf_wifi_scan_entry);
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	RESET_FAKE(zf_storage_in_use);
	RESET_FAKE(zf_storage_request);
	storage_request_expected = 0;
	memset(&storage_busy, 0, sizeof(storage_busy));
	zf_storage_in_use_fake.custom_fake = fake_storage_in_use;
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	RESET_FAKE(zf_benchmark_request);
	benchmark_expected = 0;
	zf_benchmark_request_fake.custom_fake = fake_benchmark;
#endif
	FFF_RESET_HISTORY();
	reboot_expected = led_expected = joined_expected = test_start_expected = 0;
	cancel_expected = scan_start_expected = scan_entry_expected = 0;
	memset(&test_active, 0, sizeof(test_active));
	memset(&scan_active, 0, sizeof(scan_active));
	zf_led_request_fake.custom_fake = fake_led;
	zf_wifi_test_active_fake.custom_fake = fake_test_active;
	zf_wifi_scan_active_fake.custom_fake = fake_scan_active;
	zf_wifi_test_start_fake.custom_fake = fake_test_start;
	zf_wifi_scan_entry_fake.custom_fake = fake_scan_entry;
}

void verify_control_fakes(void)
{
	zassert_equal(reboot_expected, zf_board_schedule_reboot_fake.call_count);
	zassert_equal(led_expected, zf_led_request_fake.call_count);
	zassert_equal(joined_expected, zf_wifi_test_joined_fake.call_count);
	zassert_equal(test_start_expected, zf_wifi_test_start_fake.call_count);
	zassert_equal(cancel_expected, zf_wifi_test_cancel_fake.call_count);
	zassert_equal(scan_start_expected, zf_wifi_scan_start_fake.call_count);
	zassert_equal(scan_entry_expected, zf_wifi_scan_entry_fake.call_count);
	zassert_equal(test_active.count, test_active.consumed);
	zassert_equal(scan_active.count, scan_active.consumed);
#if IS_ENABLED(CONFIG_ZF_STORAGE)
	zassert_equal(storage_request_expected, zf_storage_request_fake.call_count);
	zassert_equal(storage_busy.count, storage_busy.consumed);
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	zassert_equal(benchmark_expected, zf_benchmark_request_fake.call_count);
#endif
}

void expect_board_schedule_reboot(int result)
{
	zassert_equal(reboot_expected++, zf_board_schedule_reboot_fake.call_count);
	zf_board_schedule_reboot_fake.return_val = result;
}

void expect_led_request(uint8_t colour, int result)
{
	zassert_equal(led_expected++, zf_led_request_fake.call_count);
	led_colour = colour;
	zf_led_request_fake.return_val = result;
}

#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
void expect_benchmark_request(bool start, uint32_t size, int result)
{
	zassert_equal(benchmark_expected++, zf_benchmark_request_fake.call_count);
	benchmark_start = start;
	benchmark_size = size;
	zf_benchmark_request_fake.return_val = result;
}
#endif

#if IS_ENABLED(CONFIG_ZF_STORAGE)
void expect_storage_request(int result)
{
	zassert_equal(storage_request_expected++, zf_storage_request_fake.call_count);
	zf_storage_request_fake.return_val = result;
}

void strict_storage_in_use(void)
{
	storage_busy.strict = true;
}

void expect_storage_in_use(bool result)
{
	expect_bool(&storage_busy, result);
}
#endif

void strict_wifi_test_active(void)
{
	test_active.strict = true;
}

void expect_wifi_test_active(bool result)
{
	expect_bool(&test_active, result);
}

void strict_wifi_scan_active(void)
{
	scan_active.strict = true;
}

void expect_wifi_scan_active(bool result)
{
	expect_bool(&scan_active, result);
}

void expect_wifi_test_joined(bool result)
{
	zassert_equal(joined_expected++, zf_wifi_test_joined_fake.call_count);
	zf_wifi_test_joined_fake.return_val = result;
}

void expect_wifi_test_start(const uint8_t *ssid, uint8_t length, const char *password, int result)
{
	(void)ssid;
	zassert_equal(test_start_expected++, zf_wifi_test_start_fake.call_count);
	test_length = length;
	test_password = password;
	zf_wifi_test_start_fake.return_val = result;
}

void expect_wifi_test_cancel(void)
{
	zassert_equal(cancel_expected++, zf_wifi_test_cancel_fake.call_count);
}

void expect_wifi_scan_start(int result)
{
	zassert_equal(scan_start_expected++, zf_wifi_scan_start_fake.call_count);
	zf_wifi_scan_start_fake.return_val = result;
}

void expect_wifi_scan_entry(int result)
{
	zassert_equal(scan_entry_expected++, zf_wifi_scan_entry_fake.call_count);
	zf_wifi_scan_entry_fake.return_val = result;
	scan_ssid_size = 0;
	scan_length = NULL;
	scan_rssi = NULL;
	scan_security = NULL;
}

void scan_output_ssid(const uint8_t *ssid, size_t size)
{
	zassert_true(size <= sizeof(scan_ssid));
	memcpy(scan_ssid, ssid, size);
	scan_ssid_size = size;
}

void scan_output_ssid_length(const uint8_t *length)
{
	scan_length = length;
}

void scan_output_rssi(const int8_t *rssi)
{
	scan_rssi = rssi;
}

void scan_output_security(const uint8_t *security)
{
	scan_security = security;
}
