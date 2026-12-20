/**
 * @file wifi_station_internal.h
 * @brief Private state and worker contracts shared by the Wi-Fi station components.
 */
#ifndef ZEPHYRFORGE_WIFI_STATION_INTERNAL_H
#define ZEPHYRFORGE_WIFI_STATION_INTERNAL_H

#include "wifi/wifi_driver.h"

#include <stdint.h>
#include <zephyr/kernel.h>

extern struct k_mutex wifi_lock;
extern bool retry_blocked;

#if IS_ENABLED(CONFIG_ZF_WIFI)
#define ZF_WIFI_SCAN_TIMEOUT_MS (IS_ENABLED(CONFIG_WIFI_AIROC) ? 15000 : 10000)

/** Link-machine state of the managed Wi-Fi interface. */
enum link {
	LINK_DOWN, /**< No profile owns the link. */
	LINK_CONNECTING, /**< A connect request owns the link. */
	LINK_UP, /**< Association and preferred IPv4 are verified. */
	LINK_STOPPING, /**< Cleanup is queued behind an outstanding request. */
	LINK_LEAVING, /**< A disconnect request is outstanding. */
};

/** Profile currently owning the managed link. */
enum owner {
	ZF_WIFI_OWNER_NONE, /**< No profile owns the radio state. */
	ZF_WIFI_OWNER_SAVED, /**< The saved-network lifecycle owns the radio. */
	ZF_WIFI_OWNER_TEST, /**< An explicit candidate test owns the radio. */
};

/** Scan lifecycle and retained result. */
enum scan_phase {
	SCAN_IDLE, /**< No scan is active or retained. */
	SCAN_QUEUED, /**< The scan is waiting for worker dispatch. */
	SCAN_ACTIVE, /**< The driver owns an active scan. */
	SCAN_QUARANTINED, /**< The scan timed out but driver completion is still pending. */
	SCAN_COMPLETE, /**< Results are complete and retained. */
	SCAN_FAILED, /**< The scan ended without publishable results. */
};

/** Operation serialized on the station worker. */
enum driver_action {
	DRIVER_NONE, /**< No driver operation is ready. */
	DRIVER_DISCONNECT, /**< Submit disassociation. */
	DRIVER_CONNECT, /**< Submit association. */
	DRIVER_SCAN, /**< Submit one scan. */
	DRIVER_STATUS, /**< Observe current driver state. */
};

/** Normalized asynchronous link hint. */
enum link_hint {
	LINK_HINT_NONE, /**< No asynchronous observation is pending. */
	LINK_HINT_CHANGED, /**< A link or address may have changed. */
	LINK_HINT_INTERFACE_DOWN, /**< The interface-down event must be reconciled. */
};

/** Completion of the single outstanding driver request. */
struct request_result {
	enum driver_action action; /**< Completed operation, or NONE after consumption. */
	uint16_t scan_generation; /**< Scan generation admitted with the request. */
	int status; /**< Driver request result. */
	zf_wifi_driver_link_t link; /**< Observed link state for status requests. */
	enum link_hint hint; /**< Link hint consumed by the request. */
};

struct scan_policy {
	enum scan_phase phase; /**< Current scan lifecycle state. */
	int64_t deadline_ms; /**< Admission or driver-operation deadline. */
	uint16_t generation; /**< Generation of the latest admitted scan. */
	bool invalid_result; /**< A malformed result prevents publication. */
};

extern bool saved_enabled;
extern int saved_failure;
extern int64_t retry_at;
extern struct net_if *iface;
extern enum link link;
extern enum owner owner;
extern uint8_t test_state;
extern uint8_t join_detail;
extern zf_wifi_network_t test;
extern uint8_t test_generation;
extern struct scan_policy scan_policy;
extern enum link_hint request_link_hint;
extern struct request_result request_result;

/** True while an explicit scan, test, hint, or cleanup owns the radio. */
bool zf_wifi_station_radio_busy(void);
/** True while the scan driver may still produce callbacks. */
bool zf_wifi_station_scan_driver_busy(void);
/** Copy the current saved network while the caller holds the station lock. */
int zf_wifi_station_read_network(zf_wifi_network_t *network);
/** Release the profile while retaining cleanup already in progress. */
void zf_wifi_station_release_link(void);
/** Re-enable saved-network retries after explicit work or a successful settings operation. */
void zf_wifi_station_resume_saved_network(int64_t now);
/** True while the dedicated driver work queue has an outstanding request. */
bool zf_wifi_station_worker_busy(void);
/** True when the outstanding worker request is an association attempt. */
bool zf_wifi_station_worker_connecting(void);
/** Start the dedicated driver work queue. */
void zf_wifi_station_worker_start(void);
/** Copy and submit one serialized driver request. */
int zf_wifi_station_worker_submit(enum driver_action action, const zf_wifi_network_t *network,
				  uint16_t generation, enum link_hint hint);
#if defined(ZF_TEST_WIFI_WORKER)
bool zf_wifi_station_worker_test_failure_scrubs_network(void);
#endif
#endif

#endif
