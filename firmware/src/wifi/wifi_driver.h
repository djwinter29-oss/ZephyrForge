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

/** Driver operation selected by the station lifecycle and executed by the Zephyr adapter. */
typedef enum {
	ZF_WIFI_DRIVER_NONE, /**< No driver request is ready. */
	ZF_WIFI_DRIVER_DISCONNECT, /**< Request that the station leave its current connection. */
	ZF_WIFI_DRIVER_CONNECT, /**< Request association with the supplied profile. */
	ZF_WIFI_DRIVER_SCAN, /**< Request a driver scan. */
	ZF_WIFI_DRIVER_VERIFY_UP, /**< Require association and a preferred IPv4 address. */
	ZF_WIFI_DRIVER_VERIFY_DOWN, /**< Require a confirmed down interface and no preferred IPv4 address. */
} zf_wifi_driver_action_t;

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
	ZF_WIFI_DRIVER_EVENT_UP, /**< Link or address notification; verify current state before declaring success. */
	ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED, /**< A connect result failed or was unavailable; cleanup may follow. */
	ZF_WIFI_DRIVER_EVENT_DISCONNECTED, /**< A disconnect was reported; verify the current link. */
	ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED, /**< A disconnect result was missing or reported failure. */
	ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN, /**< The interface went down; any link must be rebuilt. */
	ZF_WIFI_DRIVER_EVENT_SCAN_INVALID, /**< A malformed scan result was discarded; completion remains pending. */
	ZF_WIFI_DRIVER_EVENT_SCAN_DONE, /**< A scan finished with the given status. */
} zf_wifi_driver_event_t;

/** Receives one normalized event; status may be a Zephyr Wi-Fi status/reason or a negative errno. */
typedef void (*zf_wifi_driver_event_cb_t)(zf_wifi_driver_event_t event, int status);
/** Receives one scan result with ZF_WIFI_SECURITY_* bits; ssid is valid only until the callback returns. */
typedef void (*zf_wifi_driver_scan_cb_t)(const uint8_t *ssid, uint8_t ssid_length, int8_t rssi, uint8_t security);

/**
 * @brief Subscribe to the interface's driver events; call once before the first request.
 * Link callbacks run in net_mgmt context. Scan callbacks run directly in the radio driver's thread, in result
 * order followed by completion. An invalid result does not end the scan. Callbacks can precede request return
 * and must be thread-safe and prompt. Link notifications can be delayed or lost; verify current state.
 * @param iface Non-NULL Wi-Fi interface used by all requests; other interfaces' events are ignored.
 * @param on_event Non-NULL callback for normalized link and scan-completion events.
 * @param on_scan Non-NULL callback for individual scan results.
 */
void zf_wifi_driver_listen(struct net_if *iface, zf_wifi_driver_event_cb_t on_event, zf_wifi_driver_scan_cb_t on_scan);

/** Positive result: a synchronous leave or interface status confirmed the link is down. */
enum { ZF_WIFI_DRIVER_LINK_DOWN = 1 };

/**
 * @brief Execute one blocking operation. Serialize calls and allow only one outstanding scan until completion.
 * @param action Operation to perform.
 * @param iface The same Wi-Fi interface passed to zf_wifi_driver_listen.
 * @param network Profile required for connect; ignored otherwise. Keep it unchanged until the request returns.
 * @return For connect or scan, zero means the request was accepted. Scan completion is reported separately; connect
 *         notifications only prompt verification and do not guarantee an outcome. The caller must enforce a deadline.
 *         For disconnect, zero means accepted and ZF_WIFI_DRIVER_LINK_DOWN confirms a synchronous leave.
 *         Verify-up returns zero only when associated with preferred IPv4, ZF_WIFI_DRIVER_LINK_DOWN if down,
 *         -EAGAIN while association is pending, or -EADDRNOTAVAIL while IPv4 is pending. Verify-down returns
 *         zero only when down without preferred IPv4, or -EBUSY while cleanup is incomplete. AIROC requires
 *         a radio observation before confirming disassociation. Other failures return a negative errno.
 */
int zf_wifi_driver_request(zf_wifi_driver_action_t action, struct net_if *iface,
			   const zf_wifi_network_t *network);

#endif
