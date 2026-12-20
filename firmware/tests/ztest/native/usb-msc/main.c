/* SPDX-License-Identifier: BSD-3-Clause */
#include "storage/storage_export.h"
#include "usb/usb_device.h"
#include "usb/usb_msc.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/disk.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#define TEST_SECTORS 32u
#define TEST_SECTOR_SIZE 512u

LOG_MODULE_REGISTER(zf_storage, LOG_LEVEL_INF);

static uint8_t media[TEST_SECTORS * TEST_SECTOR_SIZE];
static struct disk_info backing_disk = {.name = "SD"};
static bool media_present;
static bool usb_owner;
static bool owner_settled = true;
static bool attached;
static bool media_locked;
static unsigned int backing_deinits;
static unsigned int disable_failures;
static unsigned int enable_failures;
static atomic_t disable_calls;
static atomic_t enable_calls;
static atomic_t wakeups;
static unsigned int detached_schedule_failures;

int zf_usb_test_work_reschedule(struct k_work_delayable *work, k_timeout_t delay)
{
	if (detached_schedule_failures != 0 && K_TIMEOUT_EQ(delay, K_MSEC(250))) {
		--detached_schedule_failures;
		return -EIO;
	}
	return k_work_reschedule(work, delay);
}

void zf_app_wakeup(void)
{
	atomic_inc(&wakeups);
}

static int backing_status(struct disk_info *disk)
{
	ARG_UNUSED(disk);
	return media_present ? DISK_STATUS_OK : DISK_STATUS_NOMEDIA;
}

static int backing_init(struct disk_info *disk)
{
	ARG_UNUSED(disk);
	return media_present ? 0 : -ENOMEDIUM;
}

static int backing_read(struct disk_info *disk, uint8_t *buffer, uint32_t sector, uint32_t count)
{
	ARG_UNUSED(disk);
	if (!media_locked || buffer == NULL || count == 0 || sector >= TEST_SECTORS ||
	    count > TEST_SECTORS - sector) {
		return -EINVAL;
	}
	memcpy(buffer, &media[sector * TEST_SECTOR_SIZE], count * TEST_SECTOR_SIZE);
	return 0;
}

static int backing_write(struct disk_info *disk, const uint8_t *buffer, uint32_t sector, uint32_t count)
{
	ARG_UNUSED(disk);
	if (!media_locked || buffer == NULL || count == 0 || sector >= TEST_SECTORS ||
	    count > TEST_SECTORS - sector) {
		return -EINVAL;
	}
	memcpy(&media[sector * TEST_SECTOR_SIZE], buffer, count * TEST_SECTOR_SIZE);
	return 0;
}

static int backing_ioctl(struct disk_info *disk, uint8_t command, void *buffer)
{
	ARG_UNUSED(disk);
	switch (command) {
	case DISK_IOCTL_CTRL_INIT:
	case DISK_IOCTL_CTRL_SYNC:
		return media_locked ? 0 : -ENOMEDIUM;
	case DISK_IOCTL_CTRL_DEINIT:
		++backing_deinits;
		return 0;
	case DISK_IOCTL_GET_SECTOR_COUNT:
		*(uint32_t *)buffer = TEST_SECTORS;
		return media_locked ? 0 : -ENOMEDIUM;
	case DISK_IOCTL_GET_SECTOR_SIZE:
		*(uint32_t *)buffer = TEST_SECTOR_SIZE;
		return media_locked ? 0 : -ENOMEDIUM;
	case DISK_IOCTL_GET_ERASE_BLOCK_SZ:
		*(uint32_t *)buffer = 1;
		return media_locked ? 0 : -ENOMEDIUM;
	default:
		return -ENOTSUP;
	}
}

static const struct disk_operations backing_ops = {
	.init = backing_init,
	.status = backing_status,
	.read = backing_read,
	.write = backing_write,
	.ioctl = backing_ioctl,
};

bool zf_storage_export_ready(uint32_t *blocks)
{
	if (blocks != NULL) {
		*blocks = TEST_SECTORS;
	}
	return media_present && usb_owner && owner_settled;
}

bool zf_storage_export_lock(uint32_t *blocks)
{
	if (!zf_storage_export_ready(blocks) || media_locked) {
		return false;
	}
	media_locked = true;
	return true;
}

void zf_storage_export_unlock(void)
{
	zassert_true(media_locked, "proxy must release each acquired ownership lock");
	media_locked = false;
}

void zf_storage_export_attach(void)
{
	attached = true;
}

bool zf_storage_export_owner(bool *usb)
{
	*usb = usb_owner;
	return owner_settled;
}

int zf_usb_device_disable(void)
{
	atomic_inc(&disable_calls);
	if (disable_failures != 0) {
		--disable_failures;
		return -EIO;
	}
	return 0;
}

int zf_usb_device_enable(void)
{
	atomic_inc(&enable_calls);
	if (enable_failures != 0) {
		--enable_failures;
		return -EIO;
	}
	return 0;
}

bool zf_usb_device_configured(void)
{
	return false;
}

void zf_usb_device_poll(void)
{
}

int zf_usb_device_init(void)
{
	return 0;
}

int64_t zf_usb_device_next_deadline(void)
{
	return INT64_MAX;
}

static void wait_calls(atomic_t *calls, atomic_val_t target)
{
	int64_t deadline = k_uptime_get() + 5000;

	while (atomic_get(calls) < target && k_uptime_get() < deadline) {
		k_sleep(K_MSEC(10));
	}
	zassert_true(atomic_get(calls) >= target, "timed out waiting for deferred USB work");
}

static void wait_reconnect(atomic_val_t disables, atomic_val_t enables)
{
	int64_t deadline = k_uptime_get() + 5000;

	while ((atomic_get(&disable_calls) < disables || atomic_get(&enable_calls) < enables) &&
	       k_uptime_get() < deadline) {
		k_sleep(K_MSEC(10));
	}
	zassert_true(atomic_get(&disable_calls) >= disables);
	zassert_true(atomic_get(&enable_calls) >= enables);
}

ZTEST(usb_msc_proxy, test_disk_callbacks_and_deferred_reconnect_retries)
{
	uint8_t written[TEST_SECTOR_SIZE];
	uint8_t readback[TEST_SECTOR_SIZE];
	uint32_t sectors = 0;
	int deinit_before;

	memset(written, 0x9b, sizeof(written));
	zassert_equal(disk_access_status("USB_SD"), DISK_STATUS_NOMEDIA);
	zassert_equal(disk_access_init("USB_SD"), -ENOMEDIUM);
	zassert_equal(disk_access_read("USB_SD", readback, 0, 1), -ENOMEDIUM);
	zassert_equal(disk_access_write("USB_SD", written, 0, 1), -ENOMEDIUM);
	zassert_equal(disk_access_ioctl("USB_SD", DISK_IOCTL_GET_SECTOR_COUNT, &sectors), -ENOMEDIUM);

	usb_owner = true;
	zassert_equal(disk_access_status("USB_SD"), DISK_STATUS_NOMEDIA,
		      "ownership without an inserted medium is not export-ready");
	media_present = true;
	zassert_ok(disk_access_init("SD"));
	zassert_equal(disk_access_status("USB_SD"), DISK_STATUS_OK);
	zassert_ok(disk_access_init("USB_SD"));
	zassert_ok(disk_access_ioctl("USB_SD", DISK_IOCTL_GET_SECTOR_COUNT, &sectors));
	zassert_equal(sectors, TEST_SECTORS);
	zassert_ok(disk_access_write("USB_SD", written, 2, 1));
	zassert_ok(disk_access_read("USB_SD", readback, 2, 1));
	zassert_mem_equal(readback, written, sizeof(written));
	zassert_equal(disk_access_read("USB_SD", readback, TEST_SECTORS, 1), -EINVAL);
	zassert_equal(disk_access_ioctl("USB_SD", 0xff, &sectors), -ENOTSUP);
	deinit_before = backing_deinits;
	zassert_ok(disk_access_ioctl("USB_SD", DISK_IOCTL_CTRL_DEINIT, NULL));
	zassert_equal(backing_deinits, deinit_before,
		      "releasing the proxy must not deinitialize the worker-owned disk");
	zassert_false(media_locked);

	usb_owner = false;
	owner_settled = false;
	zassert_equal(disk_access_status("USB_SD"), DISK_STATUS_NOMEDIA);
	owner_settled = true;
	zassert_ok(disk_access_ioctl("SD", DISK_IOCTL_CTRL_DEINIT, NULL));
}

ZTEST(usb_msc_proxy, test_reconnect_work_retries_failed_detach_and_reattach)
{
	atomic_val_t initial_disables = atomic_get(&disable_calls);
	atomic_val_t initial_enables = atomic_get(&enable_calls);

	usb_owner = true;
	owner_settled = false;
	zf_usb_msc_poll();
	k_sleep(K_MSEC(100));
	zassert_equal(atomic_get(&disable_calls), initial_disables,
		      "an unsettled storage transition must defer re-enumeration");
	owner_settled = true;
	disable_failures = 1;
	zf_usb_msc_poll();
	wait_calls(&disable_calls, initial_disables + 1);
	k_sleep(K_MSEC(100));
	zassert_equal(atomic_get(&enable_calls), initial_enables,
		      "reattach must wait for a successful detach");
	wait_reconnect(initial_disables + 2, initial_enables + 1);

	usb_owner = false;
	enable_failures = 1;
	zf_usb_msc_poll();
	wait_reconnect(initial_disables + 3, initial_enables + 3);
	zassert_true(atomic_get(&enable_calls) >= initial_enables + 3,
		     "failed deferred reattach must be retried");

	atomic_val_t completed_disables = atomic_get(&disable_calls);
	atomic_val_t completed_enables = atomic_get(&enable_calls);

	zf_usb_msc_poll();
	k_sleep(K_MSEC(100));
	zassert_equal(atomic_get(&disable_calls), completed_disables);
	zassert_equal(atomic_get(&enable_calls), completed_enables);
}

ZTEST(usb_msc_proxy, test_detached_reschedule_failure_wakes_retry)
{
	atomic_val_t initial_wakeups = atomic_get(&wakeups);
	atomic_val_t initial_disables = atomic_get(&disable_calls);
	atomic_val_t initial_enables = atomic_get(&enable_calls);

	usb_owner = !usb_owner;
	owner_settled = true;
	detached_schedule_failures = 1;
	zf_usb_msc_poll();
	wait_calls(&disable_calls, initial_disables + 1);
	k_sleep(K_MSEC(100));
	zassert_true(atomic_get(&wakeups) > initial_wakeups);
	zf_usb_msc_poll();
	wait_calls(&enable_calls, initial_enables + 1);
	atomic_val_t cleanup_disables = atomic_get(&disable_calls);
	atomic_val_t cleanup_enables = atomic_get(&enable_calls);

	usb_owner = false;
	zf_usb_msc_poll();
	wait_reconnect(cleanup_disables + 1, cleanup_enables + 1);
}

static void *setup(void)
{
	backing_disk.ops = &backing_ops;
	zassert_ok(disk_access_register(&backing_disk));
	zassert_ok(zf_usb_msc_init());
	zassert_true(attached);
	return NULL;
}

ZTEST_SUITE(usb_msc_proxy, NULL, setup, NULL, NULL, NULL);
