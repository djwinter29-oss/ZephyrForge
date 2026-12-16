#include "settings/settings.h"
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include "app/runtime.h"

#include <errno.h>
#include <string.h>

LOG_MODULE_REGISTER(zf_settings, LOG_LEVEL_INF);

#define RECORD_MAGIC 0x46434645u /* "EFCF" little-endian */
#define RECORD_VERSION 1u
#define SERVICE_BITS (ZF_WIRELESS_WIFI | ZF_WIRELESS_BLE)
#define KEY_PRESENT 1u
#define SETTINGS_PARTITION PARTITION_ID(storage_partition)
#define SETTINGS_WRITE_SIZE 256u
#define VERIFY_CHUNK_SIZE 32u

BUILD_ASSERT(SETTINGS_WRITE_SIZE >= ZF_SETTINGS_RECORD_SIZE);

#define RECORD_VERSION_OFFSET 4u
#define RECORD_SIZE_OFFSET 6u
#define RECORD_CLOCK_OFFSET 8u
#define RECORD_RESERVED_CLOCK_OFFSET 9u
#define RECORD_RADIOS_OFFSET 10u
#define RECORD_LEGACY_AUTH_OFFSET 11u
#define RECORD_SSID_LENGTH_OFFSET 12u
#define RECORD_SSID_OFFSET 13u
#define RECORD_PASSWORD_OFFSET 45u
#define RECORD_KEY_OFFSET 109u
#define RECORD_FLAGS_OFFSET 141u
#define RECORD_RESERVED_OFFSET 142u
#define RECORD_CRC_OFFSET 144u

#define SETTINGS_DISJOINT_FROM(node) \
	((uint64_t)PARTITION_OFFSET(storage_partition) + PARTITION_SIZE(storage_partition) <= \
		 (uint64_t)PARTITION_NODE_OFFSET(node) || \
	 (uint64_t)PARTITION_NODE_OFFSET(node) + DT_REG_SIZE(node) <= \
		 (uint64_t)PARTITION_OFFSET(storage_partition))
#define CHECK_READ_ONLY_AREA(node, mtd) \
	COND_CODE_1(DT_PROP_OR(node, read_only, 0), \
		(COND_CODE_1(DT_NODE_HAS_STATUS_OKAY(mtd(node)), \
			(BUILD_ASSERT(!DT_SAME_NODE(PARTITION_MTD(storage_partition), mtd(node)) || \
				SETTINGS_DISJOINT_FROM(node), \
				"settings partition overlaps read-only flash");), ())), ())
#define READ_ONLY_MAPPED(node) CHECK_READ_ONLY_AREA(node, DT_MTD_FROM_MAPPED_PARTITION)
#define READ_ONLY_FIXED(node) CHECK_READ_ONLY_AREA(node, DT_MTD_FROM_PARTITION)
#define READ_ONLY_SUBPARTITION(node) CHECK_READ_ONLY_AREA(node, DT_MTD_FROM_FIXED_SUBPARTITION)
#define READ_ONLY_FIXED_TABLE(node) DT_FOREACH_CHILD(node, READ_ONLY_FIXED)
#define READ_ONLY_SUBPARTITION_TABLE(node) DT_FOREACH_CHILD(node, READ_ONLY_SUBPARTITION)

DT_FOREACH_STATUS_OKAY(zephyr_mapped_partition, READ_ONLY_MAPPED)
DT_FOREACH_STATUS_OKAY(fixed_partitions, READ_ONLY_FIXED_TABLE)
DT_FOREACH_STATUS_OKAY(fixed_subpartitions, READ_ONLY_SUBPARTITION_TABLE)

static void clear_sensitive(void *buffer, size_t size)
{
	volatile uint8_t *bytes = buffer;

	while (size--) {
		*bytes++ = 0;
	}
}

static int settings_read(uint8_t *record, size_t size)
{
	const struct flash_area *area;
	int err = flash_area_open(SETTINGS_PARTITION, &area);

	if (!err) {
		err = flash_area_read(area, 0, record, size);
		flash_area_close(area);
	}
	return err;
}

static int settings_write(const uint8_t record[SETTINGS_WRITE_SIZE])
{
	uint8_t verify[VERIFY_CHUNK_SIZE];
	const struct flash_area *area;
	struct flash_pages_info page;
	size_t alignment;
	int64_t started;
	int err = flash_area_open(SETTINGS_PARTITION, &area);

	if (err) {
		return err;
	}
	err = flash_get_page_info_by_offs(area->fa_dev, area->fa_off, &page);
	if (err) {
		goto close;
	}
	if (page.start_offset != area->fa_off || page.size < SETTINGS_WRITE_SIZE || page.size > area->fa_size) {
		err = -EINVAL;
		goto close;
	}
	alignment = flash_area_align(area);
	if (alignment == 0 || (uint64_t)page.start_offset % alignment != 0 ||
	    SETTINGS_WRITE_SIZE % alignment != 0) {
		err = -EINVAL;
		goto close;
	}
	started = k_uptime_get();
	err = flash_area_erase(area, 0, page.size);
	if (!err) {
		err = flash_area_write(area, 0, record, SETTINGS_WRITE_SIZE);
	}
	for (size_t pos = 0; !err && pos < SETTINGS_WRITE_SIZE; pos += sizeof(verify)) {
		size_t length = MIN(sizeof(verify), SETTINGS_WRITE_SIZE - pos);

		err = flash_area_read(area, pos, verify, length);
		if (!err && memcmp(verify, record + pos, length) != 0) {
			err = -EIO;
		}
	}
	clear_sensitive(verify, sizeof(verify));
	LOG_INF("Flash operation: %lld ms, result %d", (long long)(k_uptime_get() - started), err);
close:
	flash_area_close(area);
	return err;
}

struct settings {
	uint8_t sysclk;
	uint8_t disabled;
	uint8_t ssid_length;
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t key[ZF_BLE_KEY_SIZE];
	uint8_t flags;
};

struct boot_settings {
	uint8_t sysclk;
	uint8_t disabled;
};

/* Zero is the default for every field: all radios allowed, build clock, no credentials. */
static struct settings config;
static struct boot_settings boot;
static bool flash_busy;
static zf_settings_source_t boot_source;

static void put_u16(uint8_t *out, uint16_t value)
{
	out[0] = (uint8_t)value;
	out[1] = (uint8_t)(value >> 8);
}

static void put_u32(uint8_t *out, uint32_t value)
{
	put_u16(out, (uint16_t)value);
	put_u16(out + 2, (uint16_t)(value >> 16));
}

static uint32_t get_u32(const uint8_t *in)
{
	return (uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
}

static bool zero(const uint8_t *data, size_t size)
{
	while (size--) {
		if (*data++) {
			return false;
		}
	}
	return true;
}

static bool password_valid(const char *password, size_t capacity)
{
	size_t length = 0;

	while (length < capacity && password[length]) {
		++length;
	}
	return length < capacity && (length == 0 || (length >= 8 && length <= 63));
}

static void encode(const struct settings *config, uint8_t record[ZF_SETTINGS_RECORD_SIZE])
{
	memset(record, 0, ZF_SETTINGS_RECORD_SIZE);
	put_u32(record, RECORD_MAGIC);
	put_u16(record + RECORD_VERSION_OFFSET, RECORD_VERSION);
	put_u16(record + RECORD_SIZE_OFFSET, ZF_SETTINGS_RECORD_SIZE);
	record[RECORD_CLOCK_OFFSET] = config->sysclk;
	record[RECORD_RADIOS_OFFSET] = config->disabled;
	record[RECORD_SSID_LENGTH_OFFSET] = config->ssid_length;
	memcpy(record + RECORD_SSID_OFFSET, config->ssid, sizeof(config->ssid));
	memcpy(record + RECORD_PASSWORD_OFFSET, config->password, sizeof(config->password));
	memcpy(record + RECORD_KEY_OFFSET, config->key, sizeof(config->key));
	record[RECORD_FLAGS_OFFSET] = config->flags;
	put_u32(record + RECORD_CRC_OFFSET, crc32_ieee(record, RECORD_CRC_OFFSET));
}

static bool decode(const uint8_t record[ZF_SETTINGS_RECORD_SIZE], struct settings *config)
{
	const char *password = (const char *)record + RECORD_PASSWORD_OFFSET;
	size_t password_length;

	if (get_u32(record) != RECORD_MAGIC || record[RECORD_VERSION_OFFSET] != RECORD_VERSION ||
	    record[RECORD_VERSION_OFFSET + 1] != 0 || record[RECORD_SIZE_OFFSET] != ZF_SETTINGS_RECORD_SIZE ||
	    record[RECORD_SIZE_OFFSET + 1] != 0 ||
	    get_u32(record + RECORD_CRC_OFFSET) != crc32_ieee(record, RECORD_CRC_OFFSET)) {
		return false;
	}
	if (record[RECORD_CLOCK_OFFSET] > ZF_SYSCLK_MAX_PROFILE || record[RECORD_RESERVED_CLOCK_OFFSET] != 0 ||
	    (record[RECORD_RADIOS_OFFSET] & ~SERVICE_BITS) || record[RECORD_LEGACY_AUTH_OFFSET] > 3u ||
	    record[RECORD_SSID_LENGTH_OFFSET] > ZF_SSID_MAX_BYTES ||
	    !zero(record + RECORD_SSID_OFFSET + record[RECORD_SSID_LENGTH_OFFSET],
		  ZF_SSID_MAX_BYTES - record[RECORD_SSID_LENGTH_OFFSET]) ||
	    !password_valid(password, ZF_WIFI_PASSWORD_SIZE) || (record[RECORD_FLAGS_OFFSET] & ~KEY_PRESENT) ||
	    (!(record[RECORD_FLAGS_OFFSET] & KEY_PRESENT) && !zero(record + RECORD_KEY_OFFSET, ZF_BLE_KEY_SIZE)) ||
	    !zero(record + RECORD_RESERVED_OFFSET, RECORD_CRC_OFFSET - RECORD_RESERVED_OFFSET)) {
		return false;
	}
	password_length = strlen(password);
	if (!zero(record + RECORD_PASSWORD_OFFSET + password_length, ZF_WIFI_PASSWORD_SIZE - password_length)) {
		return false;
	}
	memset(config, 0, sizeof(*config));
	config->sysclk = record[RECORD_CLOCK_OFFSET];
	config->disabled = record[RECORD_RADIOS_OFFSET];
	config->ssid_length = record[RECORD_SSID_LENGTH_OFFSET];
	memcpy(config->ssid, record + RECORD_SSID_OFFSET, sizeof(config->ssid));
	memcpy(config->password, password, sizeof(config->password));
	memcpy(config->key, record + RECORD_KEY_OFFSET, sizeof(config->key));
	config->flags = record[RECORD_FLAGS_OFFSET];
	return true;
}

static int read_settings(struct settings *loaded, zf_settings_source_t *loaded_source)
{
	uint8_t record[ZF_SETTINGS_RECORD_SIZE];
	zf_settings_source_t result;
	int err = settings_read(record, sizeof(record));

	memset(loaded, 0, sizeof(*loaded));
	if (err) {
		result = ZF_SETTINGS_READ_ERROR;
		err = err < 0 ? err : -EIO;
	} else if (decode(record, loaded)) {
		result = ZF_SETTINGS_SAVED;
	} else {
		bool erased = true;

		for (size_t i = 0; i < sizeof(record); ++i) {
			erased &= record[i] == 0xffu;
		}
		result = erased ? ZF_SETTINGS_DEFAULTS : ZF_SETTINGS_INVALID;
		err = erased ? 0 : -EBADMSG;
	}
	if (loaded_source) {
		*loaded_source = result;
	}
	clear_sensitive(record, sizeof(record));
	return err;
}

void zf_settings_load(void)
{
	(void)read_settings(&config, &boot_source);
	boot.sysclk = config.sysclk;
	boot.disabled = config.disabled;
}

zf_settings_source_t zf_settings_boot_source(void)
{
	return boot_source;
}

zf_sysclk_profile_t zf_settings_sysclk(void)
{
	return (zf_sysclk_profile_t)config.sysclk;
}

bool zf_settings_set_sysclk(zf_sysclk_profile_t profile)
{
	if (flash_busy || (unsigned)profile > ZF_SYSCLK_MAX_PROFILE) {
		return false;
	}
	config.sysclk = (uint8_t)profile;
	return true;
}

zf_sysclk_profile_t zf_settings_boot_sysclk(void)
{
	return (zf_sysclk_profile_t)boot.sysclk;
}

uint8_t zf_settings_radios(void)
{
	return (uint8_t)(~config.disabled & SERVICE_BITS);
}

bool zf_settings_set_radios(uint8_t radios)
{
	if (flash_busy || (radios & ~SERVICE_BITS)) {
		return false;
	}
	config.disabled = (uint8_t)(~radios & SERVICE_BITS);
	return true;
}

uint8_t zf_settings_boot_radios(void)
{
	return (uint8_t)(~boot.disabled & SERVICE_BITS);
}

uint8_t zf_settings_wifi_ssid_bytes(uint8_t ssid[ZF_SSID_MAX_BYTES])
{
	memcpy(ssid, config.ssid, sizeof(config.ssid));
	return config.ssid_length;
}

bool zf_settings_set_wifi_ssid_bytes(const uint8_t *ssid, uint8_t length)
{
	if (flash_busy || length > sizeof(config.ssid) || (!ssid && length)) {
		return false;
	}
	memset(config.ssid, 0, sizeof(config.ssid));
	if (length) {
		memcpy(config.ssid, ssid, length);
	}
	config.ssid_length = length;
	return true;
}

void zf_settings_wifi_password(char password[ZF_WIFI_PASSWORD_SIZE])
{
	memcpy(password, config.password, sizeof(config.password));
}

bool zf_settings_set_wifi_password(const char *password)
{
	if (flash_busy || !password || !password_valid(password, ZF_WIFI_PASSWORD_SIZE)) {
		return false;
	}
	memset(config.password, 0, sizeof(config.password));
	memcpy(config.password, password, strlen(password));
	return true;
}

void zf_settings_ble_key(uint8_t key[ZF_BLE_KEY_SIZE])
{
	memcpy(key, config.key, sizeof(config.key));
}

bool zf_settings_set_ble_key(const uint8_t key[ZF_BLE_KEY_SIZE])
{
	if (flash_busy) {
		return false;
	}
	if (key) {
		memcpy(config.key, key, sizeof(config.key));
		config.flags |= KEY_PRESENT;
	} else {
		memset(config.key, 0, sizeof(config.key));
		config.flags &= (uint8_t)~KEY_PRESENT;
	}
	return true;
}

bool zf_settings_ble_key_configured(void)
{
	return (config.flags & KEY_PRESENT) != 0;
}

int zf_settings_save(void)
{
	uint8_t record[SETTINGS_WRITE_SIZE];
	int err;

	zf_app_lock();
	if (flash_busy) {
		zf_app_unlock();
		return -EBUSY;
	}
	encode(&config, record);
	memset(record + ZF_SETTINGS_RECORD_SIZE, 0, SETTINGS_WRITE_SIZE - ZF_SETTINGS_RECORD_SIZE);
	flash_busy = true;
	zf_app_unlock();
	err = settings_write(record);
	clear_sensitive(record, sizeof(record));
	zf_app_lock();
	if (err) {
		memset(&config, 0, sizeof(config));
		err = err < 0 ? err : -EIO;
	}
	flash_busy = false;
	zf_app_unlock();
	return err;
}

int zf_settings_discard(void)
{
	struct settings loaded;
	int err;

	zf_app_lock();
	if (flash_busy) {
		zf_app_unlock();
		return -EBUSY;
	}
	flash_busy = true;
	zf_app_unlock();
	err = read_settings(&loaded, NULL);
	zf_app_lock();
	config = loaded;
	flash_busy = false;
	zf_app_unlock();
	clear_sensitive(&loaded, sizeof(loaded));
	return err;
}
