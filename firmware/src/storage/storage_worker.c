#include "storage/storage_internal.h"

#include <errno.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_storage, LOG_LEVEL_INF);

#define OWNER_HANDOFF_DELAY_MS 1000

K_SEM_DEFINE(storage_wakeup, 0, 1);
K_SEM_DEFINE(storage_start, 0, 1);

static bool detect_irq;
static bool storage_thread_started;

void zf_storage_worker_wakeup(void)
{
	k_sem_give(&storage_wakeup);
}

/** Snapshot-only admission; SD I/O is never performed under the application lock. */
int zf_storage_request(bool usb, uint8_t transaction)
{
	zf_storage_request_t action = usb ? ZF_STORAGE_USB_OWNER : ZF_STORAGE_FIRMWARE_OWNER;
	int err = 0;

	if (!zf_storage_msc_available()) {
		return -ENOTSUP;
	}
	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	if (zf_storage_internal.request_pending || zf_storage_internal.worker_busy ||
	    zf_storage_internal.exclusive_job != NULL) {
		err = -EBUSY;
	} else if (usb == zf_storage_internal.snapshot.msc_enabled) {
		err = 0;
	} else if (usb && (!zf_storage_internal.snapshot.sample_valid ||
			   !zf_storage_internal.snapshot.initialized ||
			   !zf_storage_internal.snapshot.block_count)) {
		err = -ENOMEDIUM;
	} else {
		zf_storage_internal.request_generation = zf_storage_internal.media_generation;
		zf_storage_internal.request_transaction = transaction;
		zf_storage_internal.request_ready_at = k_uptime_get() + OWNER_HANDOFF_DELAY_MS;
		zf_storage_internal.request_pending = true;
		zf_storage_internal.worker_busy = true;
		zf_storage_internal.snapshot.sample_valid = false;
		zf_storage_internal.snapshot.msc_transition_pending = true;
		zf_storage_internal.request_action = action;
		k_sem_give(&storage_wakeup);
	}
	k_mutex_unlock(&zf_storage_snapshot_lock);
	return err;
}

void zf_storage_result_read(uint8_t transaction)
{
	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	if (zf_storage_internal.request_pending &&
	    zf_storage_internal.request_transaction == transaction) {
		int64_t ready_at = k_uptime_get() + 50;

		if (ready_at < zf_storage_internal.request_ready_at) {
			zf_storage_internal.request_ready_at = ready_at;
			k_sem_give(&storage_wakeup);
		}
	}
	k_mutex_unlock(&zf_storage_snapshot_lock);
}

int zf_storage_run_exclusive(zf_storage_exclusive_job_t job, void *context)
{
	int err = 0;

	if (job == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	if (zf_storage_internal.request_pending || zf_storage_internal.worker_busy) {
		err = -EBUSY;
	} else if (zf_storage_internal.snapshot.msc_enabled) {
		err = -EACCES;
	} else if (!zf_storage_internal.snapshot.sample_valid ||
		   !zf_storage_internal.snapshot.initialized) {
		err = -ENOMEDIUM;
	} else if (zf_storage_internal.snapshot.filesystem_format == 0) {
		err = -ENODEV;
	} else if (zf_storage_internal.exclusive_job != NULL) {
		err = -EBUSY;
	} else {
		zf_storage_internal.exclusive_job = job;
		zf_storage_internal.exclusive_context = context;
		zf_storage_internal.exclusive_generation = zf_storage_internal.media_generation;
		zf_storage_internal.worker_busy = true;
		zf_storage_internal.snapshot.sample_valid = false;
		zf_storage_internal.media_removed = false;
		k_sem_give(&storage_wakeup);
	}
	k_mutex_unlock(&zf_storage_snapshot_lock);
	return err;
}

static void storage_worker(void *a, void *b, void *c)
{
	int last_sample = zf_storage_internal.last_presence ? 1 : 0;
	int64_t debounce_until = 0;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	(void)k_sem_take(&storage_start, K_FOREVER);
	while (true) {
		int present = zf_storage_gpio_read_presence();
		zf_storage_request_t action = ZF_STORAGE_NO_REQUEST;
		zf_storage_exclusive_job_t job = NULL;
		void *job_context = NULL;
		bool job_cancelled = false;
		int64_t now = k_uptime_get();

		if (present < 0) {
			LOG_ERR("SD card-detect read failed: %d", present);
		} else {
			present = present != 0;
			if (last_sample >= 0 && present != last_sample) {
				debounce_until = now + ZF_STORAGE_DEBOUNCE_MS;
			}
			last_sample = present;
		}
		k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
		if (present < 0 || (present != 0) != zf_storage_internal.last_presence) {
			zf_storage_internal.last_presence = present > 0;
			++zf_storage_internal.media_generation;
		}
		if (zf_storage_internal.request_pending && now >= zf_storage_internal.request_ready_at) {
			action = zf_storage_internal.request_action;
			if (zf_storage_internal.request_generation != zf_storage_internal.media_generation) {
				action = ZF_STORAGE_CANCEL_REQUEST;
				LOG_WRN("SD ownership request cancelled: card changed");
			}
			zf_storage_internal.request_pending = false;
		}
		if (!zf_storage_internal.request_pending && zf_storage_internal.exclusive_job != NULL) {
			job = zf_storage_internal.exclusive_job;
			job_context = zf_storage_internal.exclusive_context;
			job_cancelled =
				zf_storage_internal.exclusive_generation != zf_storage_internal.media_generation;
			zf_storage_internal.exclusive_job = NULL;
			zf_storage_internal.exclusive_context = NULL;
		}
		k_mutex_unlock(&zf_storage_snapshot_lock);
		k_mutex_lock(&zf_storage_media_lock, K_FOREVER);
		if (job != NULL) {
			job(job_context, job_cancelled);
			int after = zf_storage_gpio_read_presence();

			present = present > 0 ? after : present;
			now = k_uptime_get();
			if (present >= 0 && present != last_sample) {
				debounce_until = now + ZF_STORAGE_DEBOUNCE_MS;
				last_sample = present;
			}
			action = ZF_STORAGE_NO_REQUEST;
		}
		zf_storage_policy_poll(present, now, action);
		k_mutex_unlock(&zf_storage_media_lock);
		int64_t wait_now = k_uptime_get();
		int64_t wake_at = INT64_MAX;

		if (present < 0) {
			wake_at = wait_now + ZF_STORAGE_RETRY_MS;
		} else if (!detect_irq) {
			wake_at = wait_now + ZF_STORAGE_POLL_MS;
		} else if (debounce_until > wait_now) {
			wake_at = debounce_until;
		}
		k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
		if (zf_storage_internal.request_pending &&
		    zf_storage_internal.request_ready_at < wake_at) {
			wake_at = zf_storage_internal.request_ready_at;
		}
		if (present > 0 && !zf_storage_internal.snapshot.msc_enabled &&
		    (!zf_storage_internal.snapshot.initialized ||
		     zf_storage_internal.snapshot.filesystem_format == 0) &&
		    wait_now + ZF_STORAGE_RETRY_MS < wake_at) {
			wake_at = wait_now + ZF_STORAGE_RETRY_MS;
		}
		k_mutex_unlock(&zf_storage_snapshot_lock);
		k_timeout_t timeout = wake_at == INT64_MAX ? K_FOREVER : K_MSEC(MAX(0, wake_at - wait_now));

		(void)k_sem_take(&storage_wakeup, timeout);
	}
}

K_THREAD_STACK_DEFINE(storage_stack, 4096);
static struct k_thread storage_thread;

void zf_storage_init(void)
{
	int64_t started = k_uptime_get();
	int present;
	int err = zf_storage_gpio_init(&detect_irq, &present);
	if (err != 0) {
		LOG_ERR("SD service setup failed: %d after %lld ms", err,
			(long long)(k_uptime_get() - started));
		zf_storage_policy_init(false, false, k_uptime_get());
		return;
	}
	zf_storage_internal.last_presence = present != 0;
	zf_storage_policy_init(true, zf_storage_internal.last_presence, k_uptime_get());
	k_thread_create(&storage_thread, storage_stack, K_THREAD_STACK_SIZEOF(storage_stack),
			storage_worker, NULL, NULL, NULL, 5, 0, K_NO_WAIT);
	storage_thread_started = true;
	k_thread_name_set(&storage_thread, "sd-storage");
	LOG_INF("SD service setup completed in %lld ms", (long long)(k_uptime_get() - started));
}

void zf_storage_start(void)
{
	if (storage_thread_started) {
		k_sem_give(&storage_start);
	}
}
