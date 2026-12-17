#include "settings/settings.h"
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include "app/runtime.h"

#include <errno.h>
#include <string.h>

LOG_MODULE_REGISTER(zf_settings, LOG_LEVEL_INF);

#define RECORD_MAGIC 0x46434645u /* "EFCF" little-endian */
#define RECORD_VERSION 1u
#define SETTINGS_PARTITION PARTITION_ID(storage_partition)
#define SETTINGS_WRITE_SIZE 256u
#define VERIFY_CHUNK_SIZE 32u

BUILD_ASSERT(SETTINGS_WRITE_SIZE >= ZF_SETTINGS_RECORD_SIZE);

#define RECORD_VERSION_OFFSET 4u
#define RECORD_SIZE_OFFSET 6u
#define RECORD_SSID_LENGTH_OFFSET 8u
#define RECORD_SSID_OFFSET 9u
#define RECORD_PASSWORD_LENGTH_OFFSET 41u
#define RECORD_PASSWORD_OFFSET 42u
#define RECORD_KEY_LENGTH_OFFSET 105u
#define RECORD_KEY_OFFSET 106u
#define RECORD_CRC_OFFSET 169u

BUILD_ASSERT(RECORD_CRC_OFFSET + sizeof(uint32_t) == ZF_SETTINGS_RECORD_SIZE);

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
	uint8_t ssid_length;
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t password_length;
	uint8_t password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t key_length;
	uint8_t key[ZF_BLE_KEY_MAX];
};

/* Zero represents absent credentials. */
static struct settings config;
static bool flash_busy;

static bool zero(const uint8_t *data, size_t size)
{
	while (size--) {
		if (*data++) {
			return false;
		}
	}
	return true;
}

static bool password_valid(const uint8_t *password, uint8_t length)
{
	return length == 0 || (password && length >= 8 && length < ZF_WIFI_PASSWORD_SIZE &&
			       memchr(password, 0, length) == NULL);
}

static void encode(const struct settings *config, uint8_t record[ZF_SETTINGS_RECORD_SIZE])
{
	memset(record, 0, ZF_SETTINGS_RECORD_SIZE);
	sys_put_le32(RECORD_MAGIC, record);
	sys_put_le16(RECORD_VERSION, record + RECORD_VERSION_OFFSET);
	sys_put_le16(ZF_SETTINGS_RECORD_SIZE, record + RECORD_SIZE_OFFSET);
	record[RECORD_SSID_LENGTH_OFFSET] = config->ssid_length;
	memcpy(record + RECORD_SSID_OFFSET, config->ssid, sizeof(config->ssid));
	record[RECORD_PASSWORD_LENGTH_OFFSET] = config->password_length;
	memcpy(record + RECORD_PASSWORD_OFFSET, config->password, sizeof(config->password) - 1);
	record[RECORD_KEY_LENGTH_OFFSET] = config->key_length;
	memcpy(record + RECORD_KEY_OFFSET, config->key, sizeof(config->key));
	sys_put_le32(crc32_ieee(record, RECORD_CRC_OFFSET), record + RECORD_CRC_OFFSET);
}

static bool decode(const uint8_t record[ZF_SETTINGS_RECORD_SIZE], struct settings *config)
{
	if (sys_get_le32(record) != RECORD_MAGIC || sys_get_le16(record + RECORD_VERSION_OFFSET) != RECORD_VERSION ||
	    sys_get_le16(record + RECORD_SIZE_OFFSET) != ZF_SETTINGS_RECORD_SIZE ||
	    sys_get_le32(record + RECORD_CRC_OFFSET) != crc32_ieee(record, RECORD_CRC_OFFSET)) {
		return false;
	}
	if (record[RECORD_SSID_LENGTH_OFFSET] > ZF_SSID_MAX_BYTES ||
	    !zero(record + RECORD_SSID_OFFSET + record[RECORD_SSID_LENGTH_OFFSET],
		  ZF_SSID_MAX_BYTES - record[RECORD_SSID_LENGTH_OFFSET]) ||
	    !password_valid(record + RECORD_PASSWORD_OFFSET, record[RECORD_PASSWORD_LENGTH_OFFSET]) ||
	    (!record[RECORD_SSID_LENGTH_OFFSET] && record[RECORD_PASSWORD_LENGTH_OFFSET]) ||
	    !zero(record + RECORD_PASSWORD_OFFSET + record[RECORD_PASSWORD_LENGTH_OFFSET],
		  ZF_WIFI_PASSWORD_SIZE - 1 - record[RECORD_PASSWORD_LENGTH_OFFSET]) ||
	    record[RECORD_KEY_LENGTH_OFFSET] > ZF_BLE_KEY_MAX ||
	    !zero(record + RECORD_KEY_OFFSET + record[RECORD_KEY_LENGTH_OFFSET],
		  ZF_BLE_KEY_MAX - record[RECORD_KEY_LENGTH_OFFSET])) {
		return false;
	}
	memset(config, 0, sizeof(*config));
	config->ssid_length = record[RECORD_SSID_LENGTH_OFFSET];
	memcpy(config->ssid, record + RECORD_SSID_OFFSET, sizeof(config->ssid));
	config->password_length = record[RECORD_PASSWORD_LENGTH_OFFSET];
	memcpy(config->password, record + RECORD_PASSWORD_OFFSET, sizeof(config->password) - 1);
	config->key_length = record[RECORD_KEY_LENGTH_OFFSET];
	memcpy(config->key, record + RECORD_KEY_OFFSET, sizeof(config->key));
	return true;
}

static int read_settings(struct settings *loaded)
{
	uint8_t record[ZF_SETTINGS_RECORD_SIZE];
	int err = settings_read(record, sizeof(record));

	memset(loaded, 0, sizeof(*loaded));
	if (err) {
		err = err < 0 ? err : -EIO;
	} else if (!decode(record, loaded)) {
		bool erased = true;

		for (size_t i = 0; i < sizeof(record); ++i) {
			erased &= record[i] == 0xffu;
		}
		err = erased ? 0 : -EBADMSG;
	}
	clear_sensitive(record, sizeof(record));
	return err;
}

const uint8_t *zf_settings_wifi_ssid(uint8_t *length)
{
	*length = config.ssid_length;
	return *length ? config.ssid : NULL;
}

bool zf_settings_set_wifi_ssid_bytes(const uint8_t *ssid, uint8_t length)
{
	if (flash_busy || length > sizeof(config.ssid) || (!ssid && length)) {
		return false;
	}
	if (length) {
		memmove(config.ssid, ssid, length);
	} else {
		clear_sensitive(config.password, sizeof(config.password));
		config.password_length = 0;
	}
	memset(config.ssid + length, 0, sizeof(config.ssid) - length);
	config.ssid_length = length;
	return true;
}

const uint8_t *zf_settings_wifi_password(uint8_t *length)
{
	*length = config.password_length;
	return *length ? config.password : NULL;
}

bool zf_settings_set_wifi_password(const uint8_t *password, uint8_t length)
{
	if (flash_busy || !password_valid(password, length) || (length && !config.ssid_length)) {
		return false;
	}
	if (length) {
		memmove(config.password, password, length);
	}
	clear_sensitive(config.password + length, sizeof(config.password) - length);
	config.password_length = length;
	return true;
}

const uint8_t *zf_settings_ble_key(uint8_t *length)
{
	*length = config.key_length;
	return *length ? config.key : NULL;
}

bool zf_settings_set_ble_key(const uint8_t *key, uint8_t length)
{
	if (flash_busy || length > sizeof(config.key) || (!key && length)) {
		return false;
	}
	if (length) {
		memmove(config.key, key, length);
	}
	clear_sensitive(config.key + length, sizeof(config.key) - length);
	config.key_length = length;
	return true;
}

bool zf_settings_reset_defaults(void)
{
	if (flash_busy) {
		return false;
	}
	memset(&config, 0, sizeof(config));
	return true;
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

int zf_settings_load(void)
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
	err = read_settings(&loaded);
	zf_app_lock();
	config = loaded;
	flash_busy = false;
	zf_app_unlock();
	clear_sensitive(&loaded, sizeof(loaded));
	return err;
}
