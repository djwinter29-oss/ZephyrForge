#include "storage/storage_internal.h"

#include "app/runtime.h"
#include "protocol/report_codec.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(zf_storage, LOG_LEVEL_INF);

K_MUTEX_DEFINE(zf_storage_media_lock);
K_MUTEX_DEFINE(zf_storage_snapshot_lock);
zf_storage_internal_t zf_storage_internal;

void zf_storage_service_publish(const zf_storage_t *storage, bool busy)
{
#if IS_ENABLED(CONFIG_ZF_USB_MSC)
	bool msc_changed;
#endif

	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
#if IS_ENABLED(CONFIG_ZF_USB_MSC)
	msc_changed = zf_storage_internal.snapshot.msc_enabled != storage->msc_enabled;
#endif
	zf_storage_internal.snapshot = *storage;
	zf_storage_internal.worker_busy = busy;
	if (zf_storage_internal.request_pending || zf_storage_internal.exclusive_job != NULL) {
		zf_storage_internal.worker_busy = true;
		zf_storage_internal.snapshot.sample_valid = false;
	}
	if (zf_storage_internal.request_pending) {
		zf_storage_internal.snapshot.msc_transition_pending = true;
	}
	k_mutex_unlock(&zf_storage_snapshot_lock);
#if IS_ENABLED(CONFIG_ZF_USB_MSC)
	if (msc_changed) {
		zf_app_wakeup();
	}
#endif
}

void zf_storage_snapshot(zf_storage_t *out)
{
	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	*out = zf_storage_internal.snapshot;
	k_mutex_unlock(&zf_storage_snapshot_lock);
}

bool zf_storage_in_use(void)
{
	bool in_use;

	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	in_use = zf_storage_internal.worker_busy || zf_storage_internal.snapshot.msc_enabled;
	k_mutex_unlock(&zf_storage_snapshot_lock);
	return in_use;
}

bool zf_storage_msc_available(void)
{
	return IS_ENABLED(CONFIG_ZF_USB_MSC) && atomic_get(&zf_storage_internal.export_attached) != 0;
}

void zf_storage_report(uint8_t sequence, uint8_t *out)
{
	zf_storage_t storage;

	zf_storage_snapshot(&storage);
	storage.sequence = sequence;
	zf_report_encode_storage(&storage, out);
}
