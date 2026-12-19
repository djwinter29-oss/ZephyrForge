#include "storage/storage_internal.h"

#include <errno.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_storage, LOG_LEVEL_INF);

/* Far below the host's 30 s SCSI command timeout; the worker only holds it between queue checkpoints. */
#define USB_LOCK_WAIT_MS 1000

bool zf_storage_export_ready(uint32_t *blocks)
{
	bool ready;

	if (!zf_storage_gpio_card_present()) {
		return false;
	}
	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	ready = zf_storage_internal.snapshot.msc_enabled && !zf_storage_internal.worker_busy &&
		zf_storage_internal.snapshot.block_count != 0;
	if (blocks != NULL) {
		*blocks = zf_storage_internal.snapshot.block_count;
	}
	k_mutex_unlock(&zf_storage_snapshot_lock);
	return ready;
}

bool zf_storage_export_lock(uint32_t *blocks)
{
	if (!zf_storage_export_ready(blocks)) {
		return false;
	}
	if (k_mutex_lock(&zf_storage_media_lock, K_MSEC(USB_LOCK_WAIT_MS)) != 0) {
		return false;
	}
	if (zf_storage_export_ready(blocks)) {
		return true;
	}
	k_mutex_unlock(&zf_storage_media_lock);
	return false;
}

void zf_storage_export_unlock(void)
{
	k_mutex_unlock(&zf_storage_media_lock);
}

void zf_storage_export_attach(void)
{
	atomic_set(&zf_storage_internal.export_attached, 1);
}

bool zf_storage_export_owner(bool *usb)
{
	bool settled;

	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	settled = !zf_storage_internal.worker_busy &&
		  !zf_storage_internal.snapshot.msc_transition_pending;
	*usb = zf_storage_internal.snapshot.msc_enabled;
	k_mutex_unlock(&zf_storage_snapshot_lock);
	return settled;
}
