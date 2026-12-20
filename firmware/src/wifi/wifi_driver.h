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
#include "settings/settings.h"

/** Authentication method used by one connection request. */
typedef enum {
	ZF_WIFI_AUTH_OPEN, /**< Open network without credential material. */
	ZF_WIFI_AUTH_PERSONAL, /**< WPA/WPA2 personal network using a PSK. */
} zf_wifi_auth_t;

/** Credential profile passed to one connect request; callers wipe it after the request returns. */
typedef struct {
	uint8_t ssid[ZF_SSID_MAX_BYTES]; /**< Raw SSID bytes. */
	uint8_t ssid_length; /**< SSID length, 1..ZF_SSID_MAX_BYTES for connect. */
	zf_wifi_auth_t auth; /**< Authentication method. */
	char password[ZF_WIFI_PASSWORD_SIZE]; /**< Empty for OPEN; NUL-terminated 8..63 bytes for PERSONAL. */
} zf_wifi_network_t;

/** Untagged link notifications; an event may describe an earlier request. */
typedef enum {
	ZF_WIFI_DRIVER_EVENT_LINK_CHANGED, /**< Untagged link or address hint; observe current state. */
	ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN, /**< The interface went down; any link must be rebuilt. */
} zf_wifi_driver_link_event_t;

/** Current externally observable state of the singleton Wi-Fi interface. */
typedef enum {
	ZF_WIFI_DRIVER_LINK_DOWN, /**< Interface is down with no address or radio association. */
	ZF_WIFI_DRIVER_LINK_PENDING, /**< Association or cleanup is incomplete. */
	ZF_WIFI_DRIVER_LINK_ASSOCIATED, /**< Radio association exists, but a preferred IPv4 address does not. */
	ZF_WIFI_DRIVER_LINK_READY, /**< Radio association and a preferred IPv4 address are present. */
} zf_wifi_driver_link_t;

/** Receives one normalized link hint. */
typedef void (*zf_wifi_driver_link_cb_t)(zf_wifi_driver_link_event_t event);
/** Receives one scan result with ZF_WIFI_SECURITY_* bits; ssid is valid only until the callback returns. */
typedef void (*zf_wifi_driver_scan_cb_t)(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security);
/**
 * @brief Receive a per-result scan error.
 * Zero or more calls may precede terminal completion. An error does not release scan ownership or end the scan.
 */
typedef void (*zf_wifi_driver_scan_error_cb_t)(int status);
/** Receives terminal scan completion from the driver. */
typedef void (*zf_wifi_driver_scan_done_cb_t)(int status);

/**
 * @brief Initialize the singleton adapter and subscribe to the interface's driver events.
 * Initialization validates the complete selected manager/offload capability set. A manager must already be registered
 * for the interface if it is intended to supply scan operations; otherwise the vendor offload API supplies them.
 * Only scan routing is cached and remains fixed after initialization. Connect, disconnect and status continue to use
 * Zephyr's current net_mgmt routing.
 * Link callbacks run in net_mgmt context. Scan callbacks run directly in the radio driver's thread, in result
 * order followed by completion. An invalid result does not end the scan. Callbacks can precede request return
 * and must be thread-safe and prompt. Link notifications can be delayed or lost; verify current state.
 * All operations may block and must run outside the application lock. The caller serializes operations, admits at
 * most one scan until completion, and callbacks must not re-enter this module.
 * @param iface Non-NULL Wi-Fi interface used by every request.
 * @param on_link Non-NULL callback for normalized link events.
 * @param on_scan Non-NULL callback for individual scan results.
 * @param on_scan_error Non-NULL callback for per-result errors.
 * @param on_scan_done Non-NULL callback for terminal scan completion.
 * @return Zero on success, -EINVAL for invalid arguments, -EALREADY after initialization, or -ENOTSUP when the
 *         selected manager/offload table lacks scan, connect, disconnect or interface-status support.
 */
int zf_wifi_driver_init(struct net_if *iface, zf_wifi_driver_link_cb_t on_link,
			zf_wifi_driver_scan_cb_t on_scan, zf_wifi_driver_scan_error_cb_t on_scan_error,
			zf_wifi_driver_scan_done_cb_t on_scan_done);

/**
 * @brief Request association with a validated profile.
 * @param network Profile; unchanged until the blocking request returns.
 * @return Zero when accepted, -EINVAL when uninitialized or invalid, or another negative errno. Acceptance does not
 *         prove readiness.
 */
int zf_wifi_driver_connect(const zf_wifi_network_t *network);

/**
 * @brief Request disassociation.
 * @return Zero when accepted, -EINVAL when uninitialized, or another negative errno. Acceptance does not prove
 *         completion.
 */
int zf_wifi_driver_disconnect(void);

/**
 * @brief Start one scan; zero means accepted and completion is reported by the scan completion callback.
 * @return Zero when accepted, -EINVAL when uninitialized, -ENOTSUP without an offload scan API, -ENETDOWN while
 *         administratively down, or another driver error.
 */
int zf_wifi_driver_scan(void);

/**
 * @brief Observe current association, preferred IPv4 and radio cleanup state.
 * @param[out] state Normalized link state on success.
 * @return Zero on a complete observation, -EINVAL when uninitialized or @p state is NULL, or another negative errno
 *         when observation is uncertain. On failure, @p state is not modified.
 */
int zf_wifi_driver_status(zf_wifi_driver_link_t *state);

#endif
