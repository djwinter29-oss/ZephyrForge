#include "platform/flash.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>

LOG_MODULE_REGISTER(zf_flash, LOG_LEVEL_INF);

#define VERIFY_CHUNK_SIZE 32u

int zf_flash_read(uint8_t partition, off_t offset, void *data, size_t size)
{
	const struct flash_area *area;
	int err;

	if (data == NULL || size == 0 || offset < 0) {
		return -EINVAL;
	}
	err = flash_area_open(partition, &area);
	if (err) {
		return err;
	}
	err = flash_area_read(area, offset, data, size);
	flash_area_close(area);
	return err;
}

int zf_flash_write_verified(uint8_t partition, off_t offset, const void *data, size_t size)
{
	const uint8_t *bytes = data;
	uint8_t verify[VERIFY_CHUNK_SIZE];
	const struct flash_area *area;
	struct flash_pages_info page;
	int64_t started;
	int err;

	if (data == NULL || size == 0 || offset < 0) {
		return -EINVAL;
	}
	err = flash_area_open(partition, &area);
	if (err) {
		return err;
	}
	if ((size_t)offset >= area->fa_size) {
		flash_area_close(area);
		return -EINVAL;
	}
	err = flash_get_page_info_by_offs(area->fa_dev, area->fa_off + offset, &page);
	if (err == 0 &&
	    (page.start_offset != area->fa_off + offset || page.size < size ||
	     page.size > area->fa_size - (size_t)offset)) {
		err = -EINVAL;
	}
	started = k_uptime_get();
	if (!err) {
		err = flash_area_erase(area, offset, page.size);
	}
	if (!err) {
		err = flash_area_write(area, offset, data, size);
	}
	for (size_t pos = 0; !err && pos < size; pos += sizeof(verify)) {
		size_t length = MIN(sizeof(verify), size - pos);

		err = flash_area_read(area, offset + pos, verify, length);
		if (!err && memcmp(verify, bytes + pos, length) != 0) {
			err = -EIO;
		}
	}
	memset(verify, 0, sizeof(verify));
	flash_area_close(area);
	LOG_DBG("Flash operation: %lld ms, result %d", (long long)(k_uptime_get() - started), err);
	return err;
}

static uint8_t queued_partition;
static off_t queued_offset;
static const void *queued_data;
static size_t queued_size;
static zf_flash_done_t queued_done;
static atomic_t write_pending;
static atomic_t queue_started;
/* Not shared with Wi-Fi requests, which can block past the host's 5 s control-result wait, nor with the system
 * queue, whose Bluetooth host work must not stall behind a flash erase. */
static struct k_work_q flash_work_queue;
K_THREAD_STACK_DEFINE(flash_work_stack, 3072);

static void flash_write_handler(struct k_work *work)
{
	zf_flash_done_t done = queued_done;
	int err = zf_flash_write_verified(queued_partition, queued_offset, queued_data, queued_size);

	ARG_UNUSED(work);
	queued_data = NULL;
	queued_size = 0;
	queued_done = NULL;
	atomic_clear(&write_pending);
	done(err);
}

static K_WORK_DEFINE(flash_write_work, flash_write_handler);

int zf_flash_write_verified_async(uint8_t partition, off_t offset, const void *data, size_t size,
				  zf_flash_done_t done)
{
	if (data == NULL || done == NULL || size == 0 || offset < 0) {
		return -EINVAL;
	}
	if (!atomic_cas(&write_pending, 0, 1)) {
		return -EBUSY;
	}
	if (atomic_cas(&queue_started, 0, 1)) {
		k_work_queue_start(&flash_work_queue, flash_work_stack, K_THREAD_STACK_SIZEOF(flash_work_stack),
				   5, NULL);
	}
	queued_partition = partition;
	queued_offset = offset;
	queued_data = data;
	queued_size = size;
	queued_done = done;
	if (k_work_submit_to_queue(&flash_work_queue, &flash_write_work) < 0) {
		queued_data = NULL;
		queued_size = 0;
		queued_done = NULL;
		atomic_clear(&write_pending);
		return -EIO;
	}
	return 0;
}
