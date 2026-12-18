/**
 * @file wifi_driver.h
 * @brief Zephyr Wi-Fi request adapter for the station lifecycle policy.
 */
#ifndef ZEPHYRFORGE_WIFI_DRIVER_H
#define ZEPHYRFORGE_WIFI_DRIVER_H

#include <stdint.h>

#include <zephyr/sys/util.h>

#include <zephyr/net/net_if.h>

#include "protocol/report_codec.h"
#include "platform/settings.h"

/** Credential profile passed to one connect request; callers wipe it after the request returns. */
typedef struct {
	uint8_t ssid[ZF_SSID_MAX_BYTES]; /**< Raw SSID bytes. */
	uint8_t ssid_length; /**< SSID length, 1..ZF_SSID_MAX_BYTES for connect. */
	char password[ZF_WIFI_PASSWORD_SIZE]; /**< NUL-terminated credential: empty or 8..63 bytes. */
} zf_wifi_network_t;

/** Driver scan timeout; AIROC scans every channel more slowly than the Espressif driver. */
#define ZF_WIFI_DRIVER_SCAN_TIMEOUT_MS (IS_ENABLED(CONFIG_WIFI_AIROC) ? 15000 : 10000)

/** Untagged notifications; a link event may describe an earlier request. */
typedef enum {
	ZF_WIFI_DRIVER_EVENT_LINK_CHANGED, /**< Untagged link or address hint; observe current state. */
	ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN, /**< The interface went down; any link must be rebuilt. */
	ZF_WIFI_DRIVER_EVENT_SCAN_INVALID, /**< A malformed scan result was discarded; completion remains pending. */
	ZF_WIFI_DRIVER_EVENT_SCAN_DONE, /**< A scan finished with the given status. */
} zf_wifi_driver_event_t;

/** Current externally observable state of the singleton Wi-Fi interface. */
typedef enum {
	ZF_WIFI_DRIVER_LINK_DOWN, /**< Interface is down with no address or radio association. */
	ZF_WIFI_DRIVER_LINK_PENDING, /**< Association or cleanup is incomplete. */
	ZF_WIFI_DRIVER_LINK_ASSOCIATED, /**< Radio association exists, but a preferred IPv4 address does not. */
	ZF_WIFI_DRIVER_LINK_READY, /**< Radio association and a preferred IPv4 address are present. */
} zf_wifi_driver_link_t;

/** Receives one normalized event; status is meaningful only for scan events. */
typedef void (*zf_wifi_driver_event_cb_t)(zf_wifi_driver_event_t event, int status);
/** Receives one scan result with ZF_WIFI_SECURITY_* bits; ssid is valid only until the callback returns. */
typedef void (*zf_wifi_driver_scan_cb_t)(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security);

/**
 * @brief Initialize the singleton adapter and subscribe to the interface's driver events.
 * Link callbacks run in net_mgmt context. Scan callbacks run directly in the radio driver's thread, in result
 * order followed by completion. An invalid result does not end the scan. Callbacks can precede request return
 * and must be thread-safe and prompt. Link notifications can be delayed or lost; verify current state.
 * The caller serializes all operations and admits at most one scan until completion.
 * @param iface Non-NULL Wi-Fi interface used by every request.
 * @param on_event Non-NULL callback for normalized link and scan-completion events.
 * @param on_scan Non-NULL callback for individual scan results.
 */
void zf_wifi_driver_init(struct net_if *iface, zf_wifi_driver_event_cb_t on_event,
			 zf_wifi_driver_scan_cb_t on_scan);

/** @brief Request association with a validated profile; zero means accepted. */
int zf_wifi_driver_connect(const zf_wifi_network_t *network);

/** @brief Request disassociation; zero means accepted, not necessarily complete. */
int zf_wifi_driver_disconnect(void);

/**
 * @brief Start one scan; zero means accepted and completion is reported by the event callback.
 * @return -ENOTSUP without an offload scan API, -ENETDOWN while administratively down, otherwise driver result.
 */
int zf_wifi_driver_scan(void);

/**
 * @brief Observe current association, preferred IPv4 and radio cleanup state.
 * @param state Output for the normalized link state.
 * @return Zero on a complete observation, or a negative errno when the observation is uncertain.
 */
int zf_wifi_driver_status(zf_wifi_driver_link_t *state);

#endif
