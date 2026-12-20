#include "settings_flash_fake.h"
#include "settings/settings.h"

#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>
#include <string.h>

static uint8_t written[256];
static const struct flash_area area = {.fa_size = 4096};

int zf_test_settings_area_open(uint8_t partition, const struct flash_area **out)
{
	zassert_equal(FIXED_PARTITION_ID(storage_partition), partition);
	*out = &area;
	return 0;
}

int zf_test_settings_area_read(const struct flash_area *fa, off_t offset, void *data, size_t size)
{
	zassert_equal(&area, fa);
	if (size == ZF_SETTINGS_RECORD_SIZE && offset == 0) {
		return zf_test_settings_read(FIXED_PARTITION_ID(storage_partition), offset, data, size);
	}
	zassert_true(offset >= 0 && (size_t)offset + size <= sizeof(written));
	memcpy(data, written + offset, size);
	return 0;
}

int zf_test_settings_area_erase(const struct flash_area *fa, off_t offset, size_t size)
{
	zassert_equal(&area, fa);
	zassert_equal(0, offset);
	zassert_equal(area.fa_size, size);
	return 0;
}

int zf_test_settings_area_write(const struct flash_area *fa, off_t offset, const void *data, size_t size)
{
	int err;

	zassert_equal(&area, fa);
	zassert_equal(0, offset);
	zassert_equal(sizeof(written), size);
	err = zf_test_settings_write(FIXED_PARTITION_ID(storage_partition), offset, data, size);
	if (!err) {
		memcpy(written, data, size);
	}
	return err;
}

uint32_t zf_test_settings_area_align(const struct flash_area *fa)
{
	zassert_equal(&area, fa);
	return 1;
}

int zf_test_settings_page_info(const struct device *dev, off_t offset, struct flash_pages_info *info)
{
	zassert_equal(area.fa_dev, dev);
	zassert_equal(area.fa_off, offset);
	info->start_offset = area.fa_off;
	info->size = area.fa_size;
	return 0;
}
