#include <zephyr/ztest.h>
#include <zephyr/sys/crc.h>
#include "settings/settings.h"
#include "platform/flash.h"
#include <zephyr/storage/flash_map.h>

#include <errno.h>
#include <string.h>

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int read_result;
static int read_calls;
static int write_result;
static int write_calls;
static bool defer_write;
static const uint8_t *queued_record;
static size_t queued_size;
static zf_settings_save_done_t queued_done;
static int save_result;

static bool set_ssid(const char *ssid)
{
	return zf_settings_set_wifi_ssid_bytes((const uint8_t *)ssid, (uint8_t)strlen(ssid));
}

void zf_app_lock(void)
{
}

void zf_app_unlock(void)
{
}

int zf_flash_read(uint8_t partition, off_t offset, void *record, size_t size)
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
	zassert_equal(sizeof(flash), size);
	++write_calls;
	if (write_result == 0) {
		memcpy(flash, record, size);
	}
	return write_result;
}

int zf_flash_write_verified_async(uint8_t partition, off_t offset, const void *record, size_t size,
				  zf_flash_done_t done)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	if (defer_write) {
		queued_record = record;
		queued_size = size;
		queued_done = done;
		return 0;
	}
	int err = flash_write(record, size);

	done(err);
	return 0;
}

static void save_done(int err)
{
	save_result = err;
}

static int save_settings(void)
{
	save_result = -EINPROGRESS;
	int err = zf_settings_save_async(save_done);

	return err == ZF_SETTINGS_SAVE_UNCHANGED ? 0 : err != 0 ? err : save_result;
}

static void complete_write(void)
{
	zf_settings_save_done_t done = queued_done;

	zassert_not_null(done);
	queued_done = NULL;
	done(flash_write(queued_record, queued_size));
	queued_record = NULL;
	queued_size = 0;
}

static void erase_flash(void)
{
	memset(flash, 0xFF, sizeof(flash));
}

static void reseal(void)
{
	uint32_t crc = crc32_ieee(flash, 144);

	flash[144] = (uint8_t)crc;
	flash[145] = (uint8_t)(crc >> 8);
	flash[146] = (uint8_t)(crc >> 16);
	flash[147] = (uint8_t)(crc >> 24);
}

static void save_valid_record(void)
{
	erase_flash();
	zf_settings_load();
	zassert_true(set_ssid("lab"));
	zassert_true(zf_settings_set_wifi_password("password"));
	zassert_equal(0, save_settings());
}

static void assert_defaults(void)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];

	zassert_equal(ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, zf_settings_radios());
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	zassert_false(zf_settings_wifi_password_configured());
	zassert_false(zf_settings_ble_key_configured());
	zassert_equal(0, zf_settings_wifi_ssid_bytes(ssid));
}

static void before(void *fixture)
{
	(void)fixture;
	read_result = 0;
	write_result = 0;
	write_calls = 0;
	defer_write = false;
	queued_record = NULL;
	queued_size = 0;
	queued_done = NULL;
	erase_flash();
	zf_settings_load();
	read_calls = 0;
	write_calls = 0;
}

ZTEST_SUITE(settings, NULL, NULL, before, NULL, NULL);

ZTEST(settings, test_sysclk_profiles_convert_to_and_from_mhz)
{
	zassert_equal(0, zf_sysclk_profile_mhz(ZF_SYSCLK_DEFAULT));
	zassert_equal(80, zf_sysclk_profile_mhz(ZF_SYSCLK_80MHZ));
	zassert_equal(160, zf_sysclk_profile_mhz(ZF_SYSCLK_160MHZ));
	zassert_equal(240, zf_sysclk_profile_mhz(ZF_SYSCLK_240MHZ));
	zassert_equal(0, zf_sysclk_profile_mhz((zf_sysclk_profile_t)4));
	zassert_equal(ZF_SYSCLK_160MHZ, zf_sysclk_profile_from_mhz(160));
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_sysclk_profile_from_mhz(0));
	zassert_false(zf_settings_set_sysclk(zf_sysclk_profile_from_mhz(200)));
}

ZTEST(settings, test_erased_flash_loads_defaults_with_both_radios)
{
	zassert_equal(ZF_SETTINGS_DEFAULTS, zf_settings_source());
	zassert_equal(ZF_SETTINGS_DEFAULTS, zf_settings_boot_source());
	assert_defaults();
	zassert_equal(ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, zf_settings_boot_radios());
}

ZTEST(settings, test_read_error_loads_defaults)
{
	save_valid_record();
	read_result = -EIO;
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_READ_ERROR, zf_settings_source());
	zassert_equal(ZF_SETTINGS_READ_ERROR, zf_settings_boot_source());
	assert_defaults();
}

ZTEST(settings, test_boot_source_distinguishes_invalid_record_and_survives_save)
{
	flash[0] = 0;
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source());
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_boot_source());
	assert_defaults();
	zassert_true(set_ssid("lab"));
	zassert_equal(0, save_settings());
	zassert_equal(ZF_SETTINGS_SAVED, zf_settings_source());
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_boot_source());
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_SAVED, zf_settings_boot_source());
}

ZTEST(settings, test_record_layout_matches_documented_offsets)
{
	uint8_t key[ZF_BLE_KEY_SIZE];

	memset(key, 0xA5, sizeof(key));
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_160MHZ));
	zassert_true(zf_settings_set_radios(ZF_WIRELESS_BLE));
	zassert_true(set_ssid("lab"));
	zassert_true(zf_settings_set_wifi_password("password"));
	zassert_true(zf_settings_set_ble_key(key));
	zassert_equal(0, save_settings());
	zassert_equal(1, write_calls);

	zassert_mem_equal("EFCF", flash, 4);
	zassert_equal(1, flash[4]);
	zassert_equal(0, flash[5]);
	zassert_equal(148, flash[6]);
	zassert_equal(0, flash[7]);
	zassert_equal(ZF_SYSCLK_160MHZ, flash[8]);
	zassert_equal(0, flash[9]);
	zassert_equal(ZF_WIRELESS_WIFI, flash[10]);
	zassert_equal(0, flash[11]);
	zassert_equal(3, flash[12]);
	zassert_mem_equal("lab", flash + 13, 3);
	zassert_str_equal("password", (const char *)flash + 45);
	zassert_mem_equal(key, flash + 109, sizeof(key));
	zassert_equal(1, flash[141]);
	zassert_equal(0, flash[142]);
	zassert_equal(0, flash[143]);
	zassert_equal(0xA11D23CCu, flash[144] | flash[145] << 8 | flash[146] << 16 | (uint32_t)flash[147] << 24);
}

ZTEST(settings, test_saved_record_round_trips_and_applies_at_next_boot)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	const uint8_t opaque[] = {'a', 0, 'b'};
	char password[ZF_WIFI_PASSWORD_SIZE];

	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_80MHZ));
	zassert_true(zf_settings_set_radios(ZF_WIRELESS_WIFI));
	zassert_true(zf_settings_set_wifi_ssid_bytes(opaque, sizeof(opaque)));
	zassert_true(zf_settings_set_wifi_password("12345678"));
	zassert_equal(0, save_settings());

	zassert_equal(ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, zf_settings_boot_radios());
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_boot_sysclk());
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_SAVED, zf_settings_source());
	zassert_equal(ZF_WIRELESS_WIFI, zf_settings_boot_radios());
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_boot_sysclk());
	zassert_equal(3, zf_settings_wifi_ssid_bytes(ssid));
	zassert_mem_equal(opaque, ssid, sizeof(opaque));
	zf_settings_wifi_password(password);
	zassert_str_equal("12345678", password);
}

ZTEST(settings, test_legacy_auth_state_is_accepted_but_new_records_reserve_the_byte)
{
	save_valid_record();
	flash[11] = 3;
	reseal();
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_SAVED, zf_settings_source());
	zassert_true(set_ssid("new-network"));
	zassert_equal(0, save_settings());
	zassert_equal(0, flash[11]);
}

ZTEST(settings, test_legacy_key_and_wifi_credentials_survive_load_and_save)
{
	uint8_t key[ZF_BLE_KEY_SIZE];
	uint8_t actual_key[ZF_BLE_KEY_SIZE];
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	char password[ZF_WIFI_PASSWORD_SIZE];

	save_valid_record();
	memset(key, 0xA5, sizeof(key));
	memcpy(flash + 109, key, sizeof(key));
	flash[141] = 1;
	reseal();
	write_calls = 0;
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_SAVED, zf_settings_source());
	zassert_equal(0, write_calls);
	zassert_true(zf_settings_ble_key_configured());
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_80MHZ));
	zassert_equal(0, save_settings());
	zf_settings_load();
	zf_settings_ble_key(actual_key);
	zassert_mem_equal(key, actual_key, sizeof(key));
	zassert_equal(3, zf_settings_wifi_ssid_bytes(ssid));
	zassert_mem_equal("lab", ssid, 3);
	zf_settings_wifi_password(password);
	zassert_str_equal("password", password);
}

ZTEST(settings, test_save_maps_positive_flash_error_to_eio)
{
	write_result = 5;
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_80MHZ));
	zassert_equal(-EIO, save_settings());
	/* A positive driver return is a failure: staged values must be discarded, not kept as saved. */
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
}

ZTEST(settings, test_decode_rejects_unterminated_password_field)
{
	save_valid_record();
	memset(flash + 45, 'q', ZF_WIFI_PASSWORD_SIZE);
	reseal();
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source());
	assert_defaults();
}

ZTEST(settings, test_unchanged_save_does_not_write_flash)
{
	uint8_t original[sizeof(flash)];

	memcpy(original, flash, sizeof(original));
	save_result = -EINPROGRESS;
	zassert_equal(ZF_SETTINGS_SAVE_UNCHANGED, zf_settings_save_async(save_done));
	zassert_equal(-EINPROGRESS, save_result);
	zassert_equal(0, read_calls);
	zassert_equal(0, write_calls);
	zassert_equal(ZF_SETTINGS_DEFAULTS, zf_settings_source());
	zassert_mem_equal(original, flash, sizeof(flash));

	flash[0] = 0;
	zf_settings_load();
	read_calls = 0;
	memcpy(original, flash, sizeof(original));
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source());
	zassert_equal(ZF_SETTINGS_SAVE_UNCHANGED, zf_settings_save_async(save_done));
	zassert_equal(-EINPROGRESS, save_result);
	zassert_equal(0, read_calls);
	zassert_equal(0, write_calls);
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source());
	zassert_mem_equal(original, flash, sizeof(flash));
}

ZTEST(settings, test_async_save_keeps_confirmed_values_visible_while_writing)
{
	char password[ZF_WIFI_PASSWORD_SIZE];

	save_valid_record();
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_80MHZ));
	zassert_true(set_ssid("next-network"));
	zassert_true(zf_settings_set_wifi_password("next-password"));
	defer_write = true;
	zassert_equal(0, zf_settings_save_async(save_done));
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
	zassert_false(set_ssid("late-change"));
	zassert_false(zf_settings_set_wifi_password("late-password"));
	zassert_false(zf_settings_set_ble_key(NULL));
	zf_settings_wifi_password(password);
	zassert_str_equal("password", password);
	complete_write();
	zassert_equal(0, save_result);
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_sysclk());
	zassert_true(set_ssid("after-save"));
	memset(password, 0, sizeof(password));
}

ZTEST(settings, test_failed_save_discards_staged_values)
{
	write_result = -EIO;
	zassert_true(zf_settings_set_radios(0));
	zassert_equal(-EIO, save_settings());
	zassert_equal(ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE, zf_settings_radios());
}

ZTEST(settings, test_discard_restores_last_saved_values)
{
	save_valid_record();
	zassert_true(set_ssid(""));
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_80MHZ));
	zf_settings_discard();
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	zassert_equal(3, zf_settings_wifi_ssid_bytes(ssid));
	zassert_mem_equal("lab", ssid, 3);
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_sysclk());
}

ZTEST(settings, test_setters_reject_invalid_values_without_change)
{
	uint8_t long_ssid[33];
	char long_password[65];

	memset(long_ssid, 'a', 33);
	memset(long_password, 'p', 64);
	long_password[64] = '\0';
	zassert_false(zf_settings_set_sysclk((zf_sysclk_profile_t)4));
	zassert_false(zf_settings_set_radios(4));
	zassert_false(zf_settings_set_wifi_ssid_bytes(NULL, 1));
	zassert_false(zf_settings_set_wifi_ssid_bytes(long_ssid, 33));
	zassert_false(zf_settings_set_wifi_password("short"));
	zassert_false(zf_settings_set_wifi_password(long_password));
	zassert_false(zf_settings_set_wifi_password(NULL));
	assert_defaults();
	zassert_equal(0, save_settings());
	zassert_equal(0, write_calls);
}

ZTEST(settings, test_password_accepts_boundary_lengths_and_empty)
{
	char password[64];

	memset(password, '~', 63);
	password[63] = '\0';
	zassert_true(zf_settings_set_wifi_password(password));
	zassert_true(zf_settings_wifi_password_configured());
	zassert_true(zf_settings_set_wifi_password(""));
	zassert_false(zf_settings_wifi_password_configured());
	/* The hosts send any non-NUL UTF-8 bytes; the record keeps that contract. */
	zassert_true(zf_settings_set_wifi_password("p\xC3\xA4sswort"));
	zassert_true(zf_settings_wifi_password_configured());
}

ZTEST(settings, test_all_zero_key_is_present_until_cleared)
{
	uint8_t key[ZF_BLE_KEY_SIZE] = {0};
	uint8_t copy[ZF_BLE_KEY_SIZE];

	zassert_true(zf_settings_set_ble_key(key));
	zassert_true(zf_settings_ble_key_configured());
	zassert_equal(0, save_settings());
	zf_settings_load();
	zassert_true(zf_settings_ble_key_configured());
	zf_settings_ble_key(copy);
	zassert_mem_equal(key, copy, sizeof(key));
	zassert_true(zf_settings_set_ble_key(NULL));
	zassert_false(zf_settings_ble_key_configured());
}

ZTEST(settings, test_corrupted_crc_loads_defaults)
{
	save_valid_record();
	flash[144] ^= 1u;
	zf_settings_load();
	zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source());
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
		{6, 147},    /* size */
		{7, 1},      /* size high byte */
		{8, 4},      /* clock profile */
		{9, 1},      /* reserved SD speed byte */
		{10, 4},     /* unknown service bit */
		{11, 4},     /* auth state */
		{12, 33},    /* SSID length */
		{20, 'x'},   /* SSID byte beyond length */
		{48, '\0'},  /* passphrase shorter than eight characters */
		{60, 'x'},   /* byte after the passphrase terminator */
		{110, 1},    /* key bytes without the present flag */
		{141, 2},    /* unknown credential flag */
		{142, 1},    /* reserved */
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		save_valid_record();
		flash[cases[i].offset] = cases[i].value;
		reseal();
		zf_settings_load();
		zassert_equal(ZF_SETTINGS_INVALID, zf_settings_source(), "invalid field accepted");
		assert_defaults();
	}
}
