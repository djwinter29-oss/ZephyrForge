#include <zephyr/ztest.h>
#include <zephyr/sys/crc.h>
#include "settings/settings.h"
#include <zephyr/storage/flash_map.h>
#include "../../settings_work_fake.h"

#include <errno.h>
#include <string.h>

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int read_result;
static int read_calls;
static int write_result;
static int write_calls;

static bool write_wifi(const char *ssid, const char *password)
{
	return zf_settings_write_wifi((const uint8_t *)ssid, (uint8_t)strlen(ssid),
				      (const uint8_t *)password, (uint8_t)strlen(password));
}

static bool password_configured(void)
{
	uint8_t length;

	zassert_ok(zf_settings_read_wifi(NULL, NULL, NULL, &length));
	return length != 0;
}

static bool key_configured(void)
{
	uint8_t length;

	zassert_ok(zf_settings_read_ble_key(NULL, &length));
	return length != 0;
}

static void check_ssid(const uint8_t *expected, uint8_t expected_length)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t length;

	zassert_ok(zf_settings_read_wifi(ssid, &length, NULL, NULL));
	zassert_equal(expected_length, length);
	if (expected_length) {
		zassert_mem_equal(expected, ssid, expected_length);
	}
}

static void check_password(const char *expected)
{
	char password[ZF_WIFI_PASSWORD_SIZE];

	zassert_ok(zf_settings_read_wifi(NULL, NULL, password, NULL));
	zassert_equal(strlen(expected), strlen(password));
	zassert_mem_equal(expected, password, strlen(expected) + 1);
}

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	++read_calls;
	zassert_equal(sizeof(flash), size);
	memcpy(record, flash, size);
	return read_result;
}

static int flash_write(const void *record, size_t size)
{
	zassert_equal(256, size);
	const uint8_t *bytes = record;

	for (size_t i = sizeof(flash); i < size; ++i) {
		zassert_equal(0, bytes[i]);
	}
	++write_calls;
	if (write_result == 0) {
		memcpy(flash, record, sizeof(flash));
	}
	return write_result;
}

int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	return flash_write(record, size);
}

static int save_settings(void)
{
	return zf_settings_save(NULL, NULL);
}

static void erase_flash(void)
{
	memset(flash, 0xFF, sizeof(flash));
}

static void reseal(void)
{
	uint32_t crc = crc32_ieee(flash, ZF_SETTINGS_RECORD_SIZE - 4);

	for (size_t i = 0; i < sizeof(crc); ++i) {
		flash[ZF_SETTINGS_RECORD_SIZE - 4 + i] = (uint8_t)(crc >> (8u * i));
	}
}

static void save_valid_record(void)
{
	erase_flash();
	zf_settings_load();
	zassert_true(write_wifi("lab", "password"));
	zassert_equal(0, save_settings());
}

static void assert_defaults(void)
{
	check_ssid(NULL, 0);
	zassert_false(password_configured());
	zassert_false(key_configured());
}

static void before(void *fixture)
{
	(void)fixture;
	read_result = 0;
	write_result = 0;
	write_calls = 0;
	zf_test_settings_work_reset();
	erase_flash();
	zf_settings_load();
	read_calls = 0;
	write_calls = 0;
}

ZTEST_SUITE(settings, NULL, NULL, before, NULL, NULL);

ZTEST(settings, test_erased_flash_loads_empty_credentials)
{
	assert_defaults();
}

ZTEST(settings, test_read_error_loads_defaults)
{
	save_valid_record();
	read_result = -EIO;
	zassert_equal(-EIO, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_invalid_record_can_be_repaired)
{
	flash[0] = 0;
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
	zassert_true(write_wifi("lab", ""));
	zassert_equal(0, save_settings());
	zassert_ok(zf_settings_load());
}

ZTEST(settings, test_record_layout_matches_documented_offsets)
{
	uint8_t key[32];

	memset(key, 0xA5, sizeof(key));
	zassert_true(write_wifi("lab", "password"));
	zassert_true(zf_settings_set_ble_key(key, sizeof(key)));
	zassert_equal(0, save_settings());
	zassert_equal(1, write_calls);

	zassert_mem_equal("EFCF", flash, 4);
	zassert_equal(1, flash[4]);
	zassert_equal(0, flash[5]);
	zassert_equal(173, flash[6]);
	zassert_equal(0, flash[7]);
	zassert_equal(3, flash[8]);
	zassert_mem_equal("lab", flash + 9, 3);
	zassert_equal(8, flash[41]);
	zassert_mem_equal("password", flash + 42, 8);
	zassert_equal(32, flash[105]);
	zassert_mem_equal(key, flash + 106, sizeof(key));
	zassert_equal(crc32_ieee(flash, 169),
		      flash[169] | flash[170] << 8 | flash[171] << 16 | (uint32_t)flash[172] << 24);
}

ZTEST(settings, test_saved_record_round_trips_and_applies_at_next_boot)
{
	const uint8_t opaque[] = {'a', 0, 'b'};

	zassert_true(zf_settings_write_wifi(opaque, sizeof(opaque), (const uint8_t *)"12345678", 8));
	zassert_equal(0, save_settings());

	zassert_ok(zf_settings_load());
	check_ssid(opaque, sizeof(opaque));
	check_password("12345678");
}

ZTEST(settings, test_key_and_wifi_credentials_survive_load_and_save)
{
	uint8_t key[32];

	save_valid_record();
	memset(key, 0xA5, sizeof(key));
	zassert_true(zf_settings_set_ble_key(key, sizeof(key)));
	zassert_ok(save_settings());
	write_calls = 0;
	zf_settings_load();
	zassert_equal(0, write_calls);
	zassert_true(key_configured());
	zassert_equal(0, save_settings());
	zassert_mem_equal(key, flash + 106, sizeof(key));
	zf_settings_load();
	zassert_true(key_configured());
	check_ssid((const uint8_t *)"lab", 3);
	check_password("password");
}

ZTEST(settings, test_save_maps_positive_flash_error_to_eio)
{
	write_result = 5;
	zassert_true(write_wifi("lab", ""));
	zassert_equal(-EIO, save_settings());
	/* A positive driver return is a failure and leaves defaults in the RAM cache. */
	assert_defaults();
}

ZTEST(settings, test_save_returns_committed_lengths_and_preserves_them_on_failure)
{
	uint8_t ssid_length;
	uint8_t key_length;

	zassert_true(write_wifi("lab", "password"));
	zassert_true(zf_settings_set_ble_key((const uint8_t *)"key", 3));
	zassert_ok(zf_settings_save(&ssid_length, &key_length));
	zassert_equal(3, ssid_length);
	zassert_equal(3, key_length);
	zassert_true(write_wifi("other", ""));
	zassert_true(zf_settings_set_ble_key(NULL, 0));
	write_result = -EBUSY;
	zassert_equal(-EIO, zf_settings_save(&ssid_length, &key_length));
	assert_defaults();
	zassert_equal(3, ssid_length);
	zassert_equal(3, key_length);
}

ZTEST(settings, test_decode_rejects_zero_inside_password)
{
	save_valid_record();
	flash[42] = 0;
	reseal();
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_save_writes_even_when_unchanged_and_repairs_invalid_record)
{
	uint8_t original[sizeof(flash)];

	memcpy(original, flash, sizeof(original));
	zassert_equal(0, save_settings());
	zassert_equal(0, read_calls);
	zassert_equal(1, write_calls);
	zassert_not_equal(0, memcmp(original, flash, sizeof(flash)));

	flash[0] = 0;
	zassert_equal(-EBADMSG, zf_settings_load());
	read_calls = 0;
	zassert_equal(0, save_settings());
	zassert_equal(0, read_calls);
	zassert_equal(2, write_calls);
	zassert_equal('E', flash[0]);
}

ZTEST(settings, test_copied_buffers_remain_valid_after_cache_changes)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	char password[ZF_WIFI_PASSWORD_SIZE];

	save_valid_record();
	zassert_ok(zf_settings_read_wifi(ssid, &ssid_length, password, NULL));
	zassert_true(write_wifi("next-network", "next-password"));
	zassert_equal(0, save_settings());
	zassert_equal(3, ssid_length);
	zassert_mem_equal("lab", ssid, 3);
	zassert_mem_equal("password", password, sizeof("password"));
}

ZTEST(settings, test_copied_credentials_fill_exact_buffers_and_clear_old_tail)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	char password[ZF_WIFI_PASSWORD_SIZE];
	char longest[ZF_WIFI_PASSWORD_SIZE];
	uint8_t length;
	uint8_t password_length;

	memset(ssid, 's', sizeof(ssid));
	memset(longest, 'p', ZF_WIFI_PASSWORD_MAX);
	longest[ZF_WIFI_PASSWORD_MAX] = '\0';
	zassert_true(zf_settings_write_wifi(ssid, sizeof(ssid), (const uint8_t *)longest, ZF_WIFI_PASSWORD_MAX));
	zassert_ok(zf_settings_read_wifi(ssid, &length, password, &password_length));
	zassert_equal(sizeof(ssid), length);
	zassert_equal(ZF_WIFI_PASSWORD_MAX, password_length);
	zassert_mem_equal(longest, password, sizeof(password));

	zassert_true(write_wifi("lab", "password"));
	zassert_ok(zf_settings_read_wifi(ssid, &length, password, NULL));
	zassert_equal(3, length);
	zassert_mem_equal("lab", ssid, length);
	for (size_t i = length; i < sizeof(ssid); ++i) {
		zassert_equal(0, ssid[i]);
	}
	zassert_mem_equal("password", password, 8);
	for (size_t i = 8; i < sizeof(password); ++i) {
		zassert_equal(0, password[i]);
	}
	zassert_ok(zf_settings_read_wifi(NULL, NULL, NULL, &password_length));
	zassert_equal(8, password_length);
	zassert_true(write_wifi("lab", ""));
	zassert_ok(zf_settings_read_wifi(NULL, NULL, password, &password_length));
	zassert_equal(0, password_length);
	for (size_t i = 0; i < sizeof(password); ++i) {
		zassert_equal(0, password[i]);
	}
}

ZTEST(settings, test_failed_save_resets_ram_to_defaults_and_discard_reloads_flash)
{
	save_valid_record();
	zf_settings_load();
	write_result = -EIO;
	zassert_true(write_wifi("changed", ""));
	zassert_equal(-EIO, save_settings());
	check_ssid(NULL, 0);
	zassert_false(password_configured());
	write_result = 0;
	zassert_ok(zf_settings_load());
	check_ssid((const uint8_t *)"lab", 3);
	zassert_true(password_configured());
}

ZTEST(settings, test_reload_discards_unsaved_credentials)
{
	save_valid_record();
	zassert_true(zf_settings_clear_wifi());
	zassert_ok(zf_settings_load());
	check_ssid((const uint8_t *)"lab", 3);
	check_password("password");
}

ZTEST(settings, test_pair_write_and_clear_preserve_bluetooth_and_flash)
{
	const uint8_t key[] = {0, 0x80, 0};
	uint8_t stored[ZF_BLE_KEY_MAX];
	uint8_t length;
	uint8_t saved[sizeof(flash)];

	save_valid_record();
	zassert_true(zf_settings_set_ble_key(key, sizeof(key)));
	zassert_ok(save_settings());
	memcpy(saved, flash, sizeof(saved));
	zassert_true(write_wifi("replacement", "password"));
	check_ssid((const uint8_t *)"replacement", 11);
	check_password("password");
	zassert_true(write_wifi("next", "next-password"));
	check_ssid((const uint8_t *)"next", 4);
	check_password("next-password");
	zassert_true(zf_settings_clear_wifi());
	check_ssid(NULL, 0);
	check_password("");
	zassert_ok(zf_settings_read_ble_key(stored, &length));
	zassert_equal(sizeof(key), length);
	zassert_mem_equal(key, stored, length);
	zassert_mem_equal(saved, flash, sizeof(saved));
	zassert_ok(zf_settings_load());
	check_ssid((const uint8_t *)"lab", 3);
	check_password("password");
}

ZTEST(settings, test_reload_reports_invalid_or_unreadable_flash_and_loads_defaults)
{
	save_valid_record();
	zassert_true(zf_settings_clear_wifi());
	read_result = -EIO;
	zassert_equal(-EIO, zf_settings_load());
	assert_defaults();

	read_result = 0;
	flash[0] = 0;
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_setters_reject_invalid_values_without_change)
{
	uint8_t long_ssid[33];
	char long_password[65];
	const uint8_t *password = (const uint8_t *)"password";

	memset(long_ssid, 'a', 33);
	memset(long_password, 'p', 64);
	long_password[64] = '\0';
	zassert_true(write_wifi("lab", "password"));
	zassert_false(zf_settings_write_wifi(NULL, 1, password, 8));
	zassert_false(zf_settings_write_wifi(long_ssid, sizeof(long_ssid), password, 8));
	zassert_false(write_wifi("changed", "short"));
	zassert_false(write_wifi("changed", long_password));
	zassert_false(zf_settings_write_wifi((const uint8_t *)"changed", 7, NULL, 8));
	zassert_false(zf_settings_write_wifi(NULL, 0, password, 8));
	zassert_false(zf_settings_write_wifi((const uint8_t *)"changed", 7, (const uint8_t *)"pass\0word", 9));
	check_ssid((const uint8_t *)"lab", 3);
	check_password("password");
	zassert_equal(0, save_settings());
	zassert_equal(1, write_calls);
}

ZTEST(settings, test_password_accepts_boundary_lengths_and_empty)
{
	char password[64];

	memset(password, '~', 63);
	password[63] = '\0';
	zassert_true(write_wifi("lab", password));
	zassert_true(password_configured());
	zassert_true(write_wifi("lab", ""));
	zassert_false(password_configured());
	/* The hosts send any non-NUL UTF-8 bytes; the record keeps that contract. */
	zassert_true(write_wifi("lab", "p\xC3\xA4sswort"));
	zassert_true(password_configured());
}

ZTEST(settings, test_maximum_password_round_trips_and_can_be_replaced)
{
	char password[64];

	memset(password, 'x', sizeof(password) - 1);
	password[sizeof(password) - 1] = '\0';
	zassert_true(write_wifi("lab", password));
	zassert_ok(save_settings());
	zassert_ok(zf_settings_load());
	check_password(password);

	zassert_true(write_wifi("lab", "password"));
	zassert_ok(save_settings());
	zassert_ok(zf_settings_load());
	check_password("password");
}

ZTEST(settings, test_all_zero_key_is_present_until_cleared)
{
	uint8_t key[ZF_BLE_KEY_MAX] = {0};

	zassert_true(zf_settings_set_ble_key(key, sizeof(key)));
	zassert_true(key_configured());
	zassert_equal(0, save_settings());
	zassert_mem_equal(key, flash + 106, sizeof(key));
	zf_settings_load();
	zassert_true(key_configured());
	zassert_true(zf_settings_set_ble_key(NULL, 0));
	zassert_false(key_configured());
}

ZTEST(settings, test_credential_lengths_and_clearing)
{
	uint8_t key[] = {0, 0x80, 0};
	uint8_t length;
	uint8_t stored[ZF_BLE_KEY_MAX];

	zassert_true(write_wifi("lab", "password"));
	zassert_true(zf_settings_set_ble_key(key, sizeof(key)));
	zassert_ok(zf_settings_read_ble_key(NULL, &length));
	zassert_equal(sizeof(key), length);
	zassert_ok(zf_settings_read_ble_key(stored, NULL));
	zassert_mem_equal(key, stored, length);
	zassert_ok(zf_settings_read_ble_key(stored, &length));
	zassert_equal(sizeof(key), length);
	zassert_mem_equal(key, stored, length);
	zassert_ok(save_settings());
	zassert_ok(zf_settings_load());
	zassert_ok(zf_settings_read_ble_key(stored, &length));
	zassert_equal(sizeof(key), length);
	zassert_mem_equal(key, stored, length);
	zassert_true(zf_settings_clear_wifi());
	check_ssid(NULL, 0);
	check_password("");
	zassert_false(zf_settings_write_wifi(NULL, 0, (const uint8_t *)"password", 8));
	zassert_false(zf_settings_set_ble_key(NULL, 1));
	zassert_false(zf_settings_set_ble_key(key, ZF_BLE_KEY_MAX + 1));
}

ZTEST(settings, test_corrupted_crc_loads_defaults)
{
	save_valid_record();
	flash[169] ^= 1u;
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_decode_rejects_oversized_password)
{
	save_valid_record();
	flash[41] = ZF_WIFI_PASSWORD_MAX + 1;
	memset(flash + 42, 'p', ZF_WIFI_PASSWORD_MAX);
	/* Keep all claimed password bytes nonzero, including the following key length. */
	flash[105] = 1;
	reseal();
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_decode_rejects_password_without_ssid)
{
	save_valid_record();
	flash[8] = 0;
	memset(flash + 9, 0, ZF_SSID_MAX_BYTES);
	reseal();
	zassert_equal(-EBADMSG, zf_settings_load());
	assert_defaults();
}

ZTEST(settings, test_invalid_fields_with_valid_crc_load_defaults)
{
	static const struct {
		uint8_t offset;
		uint8_t value;
	} cases[] = {
		{0, 'P'},    /* magic */
		{4, 2},      /* version */
		{5, 1},      /* version high byte */
		{6, 148},    /* size */
		{7, 1},      /* size high byte */
		{8, 33},     /* SSID length */
		{20, 'x'},   /* SSID byte beyond length */
		{41, 7},     /* passphrase shorter than eight characters */
		{57, 'x'},   /* byte after the passphrase */
		{105, 64},   /* key length */
		{107, 1},    /* key bytes with zero length */
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		save_valid_record();
		flash[cases[i].offset] = cases[i].value;
		reseal();
		zassert_equal(-EBADMSG, zf_settings_load(), "invalid field accepted");
		assert_defaults();
	}
}
