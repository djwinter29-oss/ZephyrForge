#include "settings_work_fake.h"
#include "settings/settings.h"

#include <zephyr/kernel.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>
#include <string.h>

static struct k_work *pending;
static bool defer_work;
static int submit_error;
static uint8_t written[256];
static const struct flash_area area = {.fa_size = 4096};

int zf_test_settings_area_open(uint8_t partition, const struct flash_area **out)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	*out = &area;
	return 0;
}

int zf_test_settings_area_read(const struct flash_area *fa, off_t offset, void *data, size_t size)
{
	zassert_equal(&area, fa);
	if (size == ZF_SETTINGS_RECORD_SIZE && offset == 0) {
		return zf_test_settings_read(PARTITION_ID(storage_partition), offset, data, size);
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
	err = zf_test_settings_write(PARTITION_ID(storage_partition), offset, data, size);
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

void zf_test_settings_work_reset(void)
{
	zassert_is_null(pending);
	defer_work = false;
	submit_error = 0;
}

void zf_test_settings_work_defer(bool defer)
{
	defer_work = defer;
}

void zf_test_settings_work_fail(int error)
{
	submit_error = error;
}

void zf_test_settings_work_run(void)
{
	struct k_work *work = pending;

	zassert_not_null(work);
	pending = NULL;
	work->handler(work);
}

void zf_test_settings_queue_start(struct k_work_q *queue, k_thread_stack_t *stack, size_t stack_size,
				  int priority, const struct k_work_queue_config *config)
{
	ARG_UNUSED(queue);
	ARG_UNUSED(stack);
	ARG_UNUSED(stack_size);
	ARG_UNUSED(priority);
	ARG_UNUSED(config);
}

int zf_test_settings_queue_submit(struct k_work_q *queue, struct k_work *work)
{
	ARG_UNUSED(queue);
	if (submit_error) {
		return submit_error;
	}
	zassert_is_null(pending);
	pending = work;
	if (!defer_work) {
		zf_test_settings_work_run();
	}
	return 1;
}
