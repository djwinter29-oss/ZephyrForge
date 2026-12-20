/* SPDX-License-Identifier: BSD-3-Clause */
#include "benchmark/benchmark_engine.h"
#include "storage/storage.h"

#include <errno.h>
#include <ff.h>
#include <string.h>
#include <zephyr/drivers/disk.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/ztest.h>

#define SECTOR_SIZE 512u
#define SECTOR_COUNT 16384u
#define MEDIA_SIZE (SECTOR_SIZE * SECTOR_COUNT)
#define BENCHMARK_PATH "SD:/EFTEST.BIN"

static uint8_t disk_data[MEDIA_SIZE];
static uint8_t format_workspace[FF_MAX_SS] __aligned(4);
static uint8_t transfer_buffer[ZF_BENCHMARK_CHUNK_SIZE] __aligned(4);
static uint8_t fill_buffer[4096] __aligned(4);
static struct disk_info disk = {.name = ZF_STORAGE_DISK_NAME};
static FATFS fatfs;
static bool media_present = true;
static bool fail_sync;
static unsigned int fail_writes;
static unsigned int write_calls;
static zf_benchmark_t published;
static bool fail_cleanup_unlink;
static bool fail_close_sync;

static int ram_status(struct disk_info *info)
{
	ARG_UNUSED(info);
	return DISK_STATUS_OK;
}

static int ram_read(struct disk_info *info, uint8_t *buffer, uint32_t sector, uint32_t count)
{
	ARG_UNUSED(info);
	if (buffer == NULL || count == 0 || sector >= SECTOR_COUNT || count > SECTOR_COUNT - sector) {
		return -EINVAL;
	}
	memcpy(buffer, &disk_data[sector * SECTOR_SIZE], count * SECTOR_SIZE);
	return 0;
}

static int ram_write(struct disk_info *info, const uint8_t *buffer, uint32_t sector, uint32_t count)
{
	ARG_UNUSED(info);
	if (buffer == NULL || count == 0 || sector >= SECTOR_COUNT || count > SECTOR_COUNT - sector) {
		return -EINVAL;
	}
	++write_calls;
	if (fail_writes != 0) {
		--fail_writes;
		return -EIO;
	}
	memcpy(&disk_data[sector * SECTOR_SIZE], buffer, count * SECTOR_SIZE);
	return 0;
}

static int ram_ioctl(struct disk_info *info, uint8_t command, void *buffer)
{
	ARG_UNUSED(info);
	switch (command) {
	case DISK_IOCTL_CTRL_INIT:
	case DISK_IOCTL_CTRL_DEINIT:
		return 0;
	case DISK_IOCTL_CTRL_SYNC:
		if (fail_sync) {
			fail_sync = false;
			return -EIO;
		}
		return 0;
	case DISK_IOCTL_GET_SECTOR_COUNT:
		*(uint32_t *)buffer = SECTOR_COUNT;
		return 0;
	case DISK_IOCTL_GET_SECTOR_SIZE:
		*(uint32_t *)buffer = SECTOR_SIZE;
		return 0;
	case DISK_IOCTL_GET_ERASE_BLOCK_SZ:
		*(uint32_t *)buffer = 1;
		return 0;
	default:
		return -ENOTSUP;
	}
}

static int ram_init(struct disk_info *info)
{
	return ram_ioctl(info, DISK_IOCTL_CTRL_INIT, NULL);
}

static const struct disk_operations disk_ops = {
	.init = ram_init,
	.status = ram_status,
	.read = ram_read,
	.write = ram_write,
	.ioctl = ram_ioctl,
};

static MKFS_PARM format = {
	.fmt = FM_ANY | FM_SFD,
	.n_fat = 1,
	.align = 0,
	.n_root = 128,
	.au_size = 0,
};

bool zf_storage_media_present(void)
{
	return media_present;
}

bool zf_benchmark_service_publish(const zf_benchmark_t *status)
{
	published = *status;
	if (fail_cleanup_unlink && status->state == ZF_BENCHMARK_CLEANUP) {
		fail_writes = 1;
	}
	if (fail_close_sync && status->state == ZF_BENCHMARK_WRITING && status->written_bytes != 0) {
		fail_sync = true;
	}
	return true;
}

static int create_file(const char *path, const uint8_t *data, UINT size)
{
	FIL file = {0};
	UINT written = 0;
	FRESULT result = f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS);

	if (result == FR_OK) {
		result = f_write(&file, data, size, &written);
	}
	if (result == FR_OK && written != size) {
		result = FR_DISK_ERR;
	}
	if (result == FR_OK) {
		result = f_close(&file);
	} else if (file.obj.fs != NULL) {
		(void)f_close(&file);
	}
	return result == FR_OK ? 0 : -EIO;
}

static void fill_volume(void)
{
	FIL file = {0};
	UINT written = 0;
	FRESULT result = f_open(&file, "SD:/FULL.BIN", FA_WRITE | FA_CREATE_NEW);

	zassert_equal(result, FR_OK);
	do {
		result = f_write(&file, fill_buffer, sizeof(fill_buffer), &written);
		zassert_equal(result, FR_OK);
	} while (written == sizeof(fill_buffer));
	zassert_true(written < sizeof(fill_buffer), "FatFs should report the final partial write");
	zassert_equal(f_close(&file), FR_OK);
}

ZTEST(filesystem_benchmark, test_production_fatfs_preflight_io_and_cleanup)
{
	uint8_t sentinel[32];
	uint8_t actual[32];
	uint32_t transferred;
	FIL file;
	FILINFO info;
	unsigned int writes_before;

	memset(sentinel, 0x6d, sizeof(sentinel));
	writes_before = write_calls;
	zassert_equal(zf_benchmark_media_preflight(1), ZF_BENCHMARK_ERROR_IO,
		      "an unformatted volume must be rejected, never formatted");
	zassert_equal(write_calls, writes_before, "preflight must not write or format an unmounted volume");
	zassert_equal(f_mkfs("SD:", &format, format_workspace, sizeof(format_workspace)), FR_OK);
	zassert_equal(f_mount(&fatfs, "SD:", 1), FR_OK);

	media_present = false;
	zassert_equal(zf_benchmark_media_preflight(1), ZF_BENCHMARK_ERROR_CARD);
	media_present = true;
	zassert_equal(zf_benchmark_media_preflight(1), 0);
	zassert_equal(zf_benchmark_media_preflight(32), ZF_BENCHMARK_ERROR_SPACE);

	zassert_ok(create_file(BENCHMARK_PATH, sentinel, sizeof(sentinel)));
	zassert_equal(zf_benchmark_media_preflight(1), ZF_BENCHMARK_ERROR_EXISTS);
	zassert_equal(f_open(&file, BENCHMARK_PATH, FA_READ), FR_OK);
	zassert_equal(f_read(&file, actual, sizeof(actual), &transferred), FR_OK);
	zassert_equal(transferred, sizeof(sentinel));
	zassert_mem_equal(actual, sentinel, sizeof(sentinel));
	zassert_equal(f_close(&file), FR_OK);

	zassert_equal(f_unlink(BENCHMARK_PATH), FR_OK);
	zassert_ok(create_file(BENCHMARK_PATH, sentinel, sizeof(sentinel)));
	zassert_equal(zf_benchmark_media_open(false), 0);
	zassert_equal(zf_benchmark_media_transfer(false, transfer_buffer, sizeof(transfer_buffer),
						 &transferred), 0);
	zassert_equal(transferred, sizeof(sentinel), "FatFs EOF must remain visible as short I/O");
	zassert_equal(zf_benchmark_media_close(), 0);
	zassert_equal(zf_benchmark_media_remove(), 0);

	fill_volume();
	zassert_equal(zf_benchmark_media_open(true), 0);
	zassert_equal(zf_benchmark_media_transfer(true, transfer_buffer, sizeof(transfer_buffer),
						 &transferred), 0);
	zassert_true(transferred < sizeof(transfer_buffer),
		     "a full FAT volume must report a short transfer rather than invented bytes");
	zassert_equal(zf_benchmark_media_close(), 0);
	zassert_equal(zf_benchmark_media_remove(), 0);

	zassert_equal(f_mount(NULL, "SD:", 0), FR_OK);
	zassert_equal(f_mkfs("SD:", &format, format_workspace, sizeof(format_workspace)), FR_OK);
	zassert_equal(f_mount(&fatfs, "SD:", 1), FR_OK);
	zf_benchmark_media_reset();
	zassert_equal(zf_benchmark_media_preflight(1), 0);
	zf_benchmark_engine_run(1);
	zassert_equal(published.state, ZF_BENCHMARK_PASSED);
	zassert_equal(published.written_bytes, 1024u * 1024u);
	zassert_equal(published.read_bytes, 1024u * 1024u);
	zassert_equal(published.mismatch_count, 0);
	zassert_equal(f_stat(BENCHMARK_PATH, &info), FR_NO_FILE,
		      "successful production benchmark removes its temporary file");

	zassert_equal(f_mount(NULL, "SD:", 0), FR_OK);
	zassert_equal(f_mkfs("SD:", &format, format_workspace, sizeof(format_workspace)), FR_OK);
	zassert_equal(f_mount(&fatfs, "SD:", 1), FR_OK);
	zf_benchmark_media_reset();
	fail_cleanup_unlink = true;
	zf_benchmark_engine_run(1);
	fail_cleanup_unlink = false;
	zassert_equal(published.state, ZF_BENCHMARK_FAILED);
	zassert_equal(published.error, ZF_BENCHMARK_ERROR_CLEANUP);
	zassert_true((published.flags & ZF_BENCHMARK_FILE_REMAINS) != 0);
	zassert_equal(f_mount(NULL, "SD:", 0), FR_OK);
	zassert_equal(f_mount(&fatfs, "SD:", 1), FR_OK);
	zassert_equal(f_stat(BENCHMARK_PATH, &info), FR_OK,
		      "failed unlink must leave the temporary file for manual cleanup");

	zassert_equal(f_mount(NULL, "SD:", 0), FR_OK);
	zassert_equal(f_mkfs("SD:", &format, format_workspace, sizeof(format_workspace)), FR_OK);
	zassert_equal(f_mount(&fatfs, "SD:", 1), FR_OK);
	zf_benchmark_media_reset();
	fail_close_sync = true;
	zf_benchmark_engine_run(1);
	fail_close_sync = false;
	zassert_equal(published.state, ZF_BENCHMARK_FAILED);
	zassert_equal(published.error, ZF_BENCHMARK_ERROR_IO);
	zassert_true((published.flags & ZF_BENCHMARK_FILE_REMAINS) != 0);
	zassert_equal(f_stat(BENCHMARK_PATH, &info), FR_OK);
	zassert_not_equal(zf_benchmark_media_result(), 0);
}

static void *setup(void)
{
	disk.ops = &disk_ops;
	zassert_ok(disk_access_register(&disk));
	return NULL;
}

ZTEST_SUITE(filesystem_benchmark, NULL, setup, NULL, NULL, NULL);
