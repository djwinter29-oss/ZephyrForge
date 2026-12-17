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

/** Cached settings and flash record; multibyte fields use little-endian byte order. */
struct settings_record {
	uint8_t magic[4]; /**< Record identifier. */
	uint8_t version[2]; /**< Record format version. */
	uint8_t size[2]; /**< Record size. */
	uint8_t ssid_length; /**< SSID length in bytes. */
	uint8_t ssid[ZF_SSID_MAX_BYTES]; /**< SSID bytes, zero-padded. */
	uint8_t password_length; /**< Wi-Fi password length in bytes. */
	uint8_t password[ZF_WIFI_PASSWORD_MAX]; /**< Password bytes, zero-padded. */
	uint8_t key_length; /**< Bluetooth credential length in bytes. */
	uint8_t key[ZF_BLE_KEY_MAX]; /**< Bluetooth credential bytes, zero-padded. */
	uint8_t crc[4]; /**< CRC-32 of the preceding record bytes. */
};

BUILD_ASSERT(offsetof(struct settings_record, crc) == 169);
BUILD_ASSERT(sizeof(struct settings_record) == ZF_SETTINGS_RECORD_SIZE);

/** Flash write block containing the record and required alignment padding. */
struct settings_write_block {
	struct settings_record record; /**< Settings record. */
	uint8_t padding[SETTINGS_WRITE_SIZE - ZF_SETTINGS_RECORD_SIZE]; /**< Zero-filled write padding. */
};

BUILD_ASSERT(sizeof(struct settings_write_block) == SETTINGS_WRITE_SIZE);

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

/* Zero represents absent credentials. All state is protected by the application lock. */
static struct settings_record config;
static bool flash_busy;
static bool wifi_retry_blocked;

static void clear_sensitive(void *buffer, size_t size)
{
	volatile uint8_t *bytes = buffer;

	while (size--) {
		*bytes++ = 0;
	}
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
	return length == 0 || (password && length >= 8 && length <= ZF_WIFI_PASSWORD_MAX &&
			       memchr(password, 0, length) == NULL);
}

static bool record_valid(const struct settings_record *record)
{
	if (sys_get_le32(record->magic) != RECORD_MAGIC || sys_get_le16(record->version) != RECORD_VERSION ||
	    sys_get_le16(record->size) != sizeof(*record) ||
	    sys_get_le32(record->crc) != crc32_ieee((const uint8_t *)record, offsetof(struct settings_record, crc))) {
		return false;
	}
	if (record->ssid_length > sizeof(record->ssid) ||
	    !password_valid(record->password, record->password_length) ||
	    (!record->ssid_length && record->password_length) ||
	    record->key_length > sizeof(record->key)) {
		return false;
	}
	if (!zero(record->ssid + record->ssid_length, sizeof(record->ssid) - record->ssid_length) ||
	    !zero(record->password + record->password_length, sizeof(record->password) - record->password_length) ||
	    !zero(record->key + record->key_length, sizeof(record->key) - record->key_length)) {
		return false;
	}
	return true;
}

static int read_settings(struct settings_record *loaded)
{
	const struct flash_area *area;
	int err = flash_area_open(SETTINGS_PARTITION, &area);

	if (!err) {
		err = flash_area_read(area, 0, loaded, sizeof(*loaded));
		flash_area_close(area);
	}
	if (err) {
		memset(loaded, 0, sizeof(*loaded));
		if (err == -EBUSY) {
			/* Reserve -EBUSY for admission failures that leave the cache unchanged. */
			LOG_ERR("Settings flash read busy; defaults loaded");
			return -EIO;
		}
		return err < 0 ? err : -EIO;
	}
	if (!record_valid(loaded)) {
		bool erased = true;
		const uint8_t *bytes = (const uint8_t *)loaded;

		for (size_t i = 0; i < sizeof(*loaded); ++i) {
			erased &= bytes[i] == 0xffu;
		}
		memset(loaded, 0, sizeof(*loaded));
		return erased ? 0 : -EBADMSG;
	}
	return 0;
}

const uint8_t *zf_settings_wifi_ssid(uint8_t *length)
{
	*length = config.ssid_length;
	return *length ? config.ssid : NULL;
}

bool zf_settings_set_wifi_ssid_bytes(const uint8_t *ssid, uint8_t length)
{
	bool changed;

	if (flash_busy || length > sizeof(config.ssid) || (!ssid && length)) {
		return false;
	}
	changed = length != config.ssid_length || (length && memcmp(config.ssid, ssid, length) != 0);
	if (changed || !length) {
		clear_sensitive(config.password, sizeof(config.password));
		config.password_length = 0;
	}
	if (changed) {
		wifi_retry_blocked = true;
	}
	if (length) {
		memmove(config.ssid, ssid, length);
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
	wifi_retry_blocked = true;
	return true;
}

bool zf_settings_wifi_retry_blocked(void)
{
	return wifi_retry_blocked;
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
	wifi_retry_blocked = true;
	return true;
}

int zf_settings_save(void)
{
	struct settings_write_block block = {0};
	int err;

	zf_app_lock();
	if (flash_busy) {
		zf_app_unlock();
		return -EBUSY;
	}
	block.record = config;
	sys_put_le32(RECORD_MAGIC, block.record.magic);
	sys_put_le16(RECORD_VERSION, block.record.version);
	sys_put_le16(sizeof(block.record), block.record.size);
	sys_put_le32(crc32_ieee((const uint8_t *)&block.record, offsetof(struct settings_record, crc)),
		     block.record.crc);
	flash_busy = true;
	zf_app_unlock();
	err = settings_write((const uint8_t *)&block);
	clear_sensitive(&block, sizeof(block));
	zf_app_lock();
	if (err) {
		memset(&config, 0, sizeof(config));
		err = err < 0 ? err : -EIO;
	}
	wifi_retry_blocked = err != 0;
	flash_busy = false;
	zf_app_unlock();
	return err;
}

int zf_settings_load(void)
{
	struct settings_record loaded;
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
	wifi_retry_blocked = err != 0;
	flash_busy = false;
	zf_app_unlock();
	clear_sensitive(&loaded, sizeof(loaded));
	return err;
}
