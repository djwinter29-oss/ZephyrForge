#include "app/runtime.h"

#include <zephyr/kernel.h>
#if defined(CONFIG_ZF_LOCK_TIMING)
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(zf_lock, LOG_LEVEL_INF);
static zf_app_lock_timing_t timing;
static int64_t lock_started_ms;
static unsigned int lock_depth;
static bool timing_changed;
#endif

K_MUTEX_DEFINE(app_lock);
K_SEM_DEFINE(service_wakeup, 0, 1);

void zf_app_lock(void)
{
#if defined(CONFIG_ZF_LOCK_TIMING)
	int64_t started = k_uptime_get();
#endif
	(void)k_mutex_lock(&app_lock, K_FOREVER);
#if defined(CONFIG_ZF_LOCK_TIMING)
	int64_t waited = k_uptime_get() - started;

	if (waited > timing.wait_ms) {
		timing.wait_ms = waited;
		timing_changed = true;
	}
	if (lock_depth++ == 0) {
		lock_started_ms = k_uptime_get();
	}
#endif
}

void zf_app_unlock(void)
{
#if defined(CONFIG_ZF_LOCK_TIMING)
	bool report = false;
	zf_app_lock_timing_t snapshot;

	if (--lock_depth == 0) {
		int64_t held = k_uptime_get() - lock_started_ms;

		if (held > timing.hold_ms) {
			timing.hold_ms = held;
			timing_changed = true;
		}
		if (timing_changed) {
			snapshot = timing;
			timing_changed = false;
			report = true;
		}
	}
#endif
	(void)k_mutex_unlock(&app_lock);
#if defined(CONFIG_ZF_LOCK_TIMING)
	if (report) {
		LOG_INF("Application mutex: hold peak %lld ms, wait peak %lld ms",
			(long long)snapshot.hold_ms, (long long)snapshot.wait_ms);
	}
#endif
}

#if defined(CONFIG_ZF_LOCK_TIMING)
void zf_app_lock_timing_snapshot(zf_app_lock_timing_t *out)
{
	(void)k_mutex_lock(&app_lock, K_FOREVER);
	*out = timing;
	(void)k_mutex_unlock(&app_lock);
}
#endif

void zf_app_wakeup(void)
{
	k_sem_give(&service_wakeup);
}

void zf_app_wait(int64_t timeout_ms)
{
	k_timeout_t timeout = timeout_ms == INT64_MAX ? K_FOREVER : K_MSEC(timeout_ms);

	(void)k_sem_take(&service_wakeup, timeout);
}
