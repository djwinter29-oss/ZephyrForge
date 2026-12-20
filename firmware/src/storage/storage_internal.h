/**
 * @file storage_internal.h
 * @brief Shared private state for storage service, worker, and USB export components.
 */
#ifndef ZEPHYRFORGE_STORAGE_INTERNAL_H
#define ZEPHYRFORGE_STORAGE_INTERNAL_H

#include "storage/storage.h"
#include "storage/storage_policy.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

/** State shared by storage implementation files; access follows the documented lock owner. */
typedef struct {
	zf_storage_t snapshot; /**< Coherent published state, guarded by zf_storage_snapshot_lock. */
	bool worker_busy; /**< The worker owns or is waiting to manipulate media; snapshot-lock guarded. */
	atomic_t export_attached; /**< USB disk proxy registration state. */
	bool request_pending; /**< One ownership handoff is queued; snapshot-lock guarded. */
	uint8_t request_transaction; /**< Correlating control transaction; snapshot-lock guarded. */
	int64_t request_ready_at; /**< Earliest handoff time; snapshot-lock guarded. */
	zf_storage_request_t request_action; /**< Queued ownership action; snapshot-lock guarded. */
	uint32_t media_generation; /**< Latches raw removal; snapshot-lock guarded. */
	uint32_t request_generation; /**< Generation captured at request admission; snapshot-lock guarded. */
	bool last_presence; /**< Worker-observed media presence. */
	bool media_removed; /**< An admitted exclusive job cannot use replacement media. */
	zf_storage_exclusive_job_t exclusive_job; /**< Queued exclusive callback; snapshot-lock guarded. */
	void *exclusive_context; /**< Borrowed callback context; snapshot-lock guarded. */
	uint32_t exclusive_generation; /**< Generation captured at exclusive-job admission. */
} zf_storage_internal_t;

extern zf_storage_internal_t zf_storage_internal;
extern struct k_mutex zf_storage_media_lock;
extern struct k_mutex zf_storage_snapshot_lock;

#define ZF_STORAGE_POLL_MS 50

/** Read raw card presence while also rejecting a latched unconsumed removal. */
bool zf_storage_gpio_card_present(void);
/**
 * @brief Initialize GPIO card detection.
 * @param interrupt_enabled Receives whether edge interrupts are enabled; false selects polling.
 * @param initial_presence Receives the initial pin level or a negative read error.
 * @return Zero when detection is usable, including polling fallback; otherwise a negative errno.
 */
int zf_storage_gpio_init(bool *interrupt_enabled, int *initial_presence);
/** Consume raw removal before polling storage policy. */
int zf_storage_gpio_read_presence(void);
/** Wake the storage worker from GPIO state changes. */
void zf_storage_worker_wakeup(void);

#endif
