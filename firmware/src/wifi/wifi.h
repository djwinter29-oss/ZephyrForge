/**
 * @file wifi.h
 * @brief Wi-Fi station: saved-network connection, candidate tests, scans and the Feature 12 Wi-Fi fields.
 *
 * Credential edits are shared by all targets; Wi-Fi-less images report the cached SSID without starting a radio.
 */
#ifndef ZEPHYRFORGE_WIFI_H
#define ZEPHYRFORGE_WIFI_H

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/util.h>
#include "protocol/management_protocol.h"
#include "protocol/report_codec.h"
#include "platform/settings.h"

/**
 * @brief Update the cached SSID, clearing its password and blocking automatic retries if it changes.
 * @param ssid SSID bytes; may be null only when length is zero.
 * @param length SSID byte length, at most ZF_SSID_MAX_BYTES.
 * @return 0 on acceptance, -EINVAL on invalid input, or -EBUSY on settings contention.
 */
int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length);
/**
 * @brief Update the cached password and block automatic retries on acceptance.
 * @param password Password bytes; may be null only when length is zero.
 * @param length Password byte length, zero or 8 through ZF_WIFI_PASSWORD_MAX.
 * @return 0 on acceptance, -EINVAL on invalid input, or -EBUSY on settings contention.
 */
int zf_wifi_set_password(const uint8_t *password, uint8_t length);
/**
 * @brief Reconcile automatic retries after settings save/reload.
 * @param result Zero permits retries, an admitted failure blocks them; -EBUSY leaves policy unchanged.
 * Call before admitting further credential edits.
 */
void zf_wifi_settings_complete(int result);

/**
 * @brief Fill the Wi-Fi fields of a Feature 12 snapshot; caller holds the application lock.
 * @param status Snapshot whose ble_state and Bluetooth-failure detail are already set. The Wi-Fi image may
 *        replace detail with a Wi-Fi join detail; it fills wifi_state, SSID, IPv4 and scan fields.
 * @return 1 when a network is configured, 0 when absent, or -EBUSY if settings are unavailable (output unchanged).
 */
int zf_wifi_status(zf_wireless_t *status);

#if IS_ENABLED(CONFIG_ZF_WIFI)
/** Start the Wi-Fi state machine with saved-network joining enabled or disabled. */
void zf_wifi_init(bool enabled);
/** Advance connects, tests and scans; call from the main service loop. */
void zf_wifi_poll(void);
/**
 * @brief Return the earliest Wi-Fi timer needing service, including overdue timers.
 * @return Uptime timestamp in milliseconds, or INT64_MAX when no timer can advance the lifecycle.
 */
int64_t zf_wifi_next_deadline(void);

/** True while a candidate test is joining (Feature 12 wifi_state 4). */
bool zf_wifi_test_active(void);
/** True while a candidate test has joined and holds the link (Feature 12 wifi_state 5). */
bool zf_wifi_test_joined(void);
/** True while a scan or its timed-out driver request is still active. */
bool zf_wifi_scan_active(void);

/**
 * @brief Start joining a candidate pair without truncating credentials.
 * @param ssid Non-null, length-delimited SSID bytes.
 * @param ssid_length SSID length, 1 through ZF_SSID_MAX_BYTES.
 * @param password Non-null NUL-terminated passphrase: empty for an open network, otherwise 8-63 bytes.
 * @return 0 on admission, -EINVAL for invalid input, -EBUSY while the driver is owned,
 *         or -ENODEV without an interface.
 * Invalid input leaves the current test and generation unchanged.
 */
int zf_wifi_test_start(const uint8_t *ssid, uint8_t ssid_length, const char *password);
/** Drop any candidate test link and return to the saved network when Wi-Fi is enabled. */
void zf_wifi_test_cancel(void);

/** Request one scan; returns 0 when started, otherwise a negative errno. */
int zf_wifi_scan_start(void);
/**
 * @brief Copy one entry from a completed scan generation under one state lock.
 * @param generation Expected scan generation.
 * @param index Entry index.
 * @param ssid Receives ZF_SSID_MAX_BYTES bytes.
 * @param ssid_length Receives the SSID byte length.
 * @param rssi Receives signal strength.
 * @param security Receives the Feature 12 security mask.
 * @return 0 on success, -EBUSY while a scan is active, -ESTALE for an unavailable generation, or -EINVAL for an
 *         out-of-range index.
 */
int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length, int8_t *rssi,
		       uint8_t *security);
#else
static inline void zf_wifi_init(bool enabled)
{
	(void)enabled;
}

static inline void zf_wifi_poll(void)
{
}

static inline int64_t zf_wifi_next_deadline(void)
{
	return INT64_MAX;
}

static inline bool zf_wifi_test_active(void)
{
	return false;
}

static inline bool zf_wifi_test_joined(void)
{
	return false;
}

static inline bool zf_wifi_scan_active(void)
{
	return false;
}

static inline int zf_wifi_test_start(const uint8_t *ssid, uint8_t ssid_length, const char *password)
{
	(void)ssid;
	(void)ssid_length;
	(void)password;
	return -ENOTSUP;
}

static inline void zf_wifi_test_cancel(void)
{
}

static inline int zf_wifi_scan_start(void)
{
	return -ENOTSUP;
}

static inline int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length,
				     int8_t *rssi, uint8_t *security)
{
	(void)generation;
	(void)index;
	(void)ssid;
	(void)ssid_length;
	(void)rssi;
	(void)security;
	return -ENOTSUP;
}
#endif

#endif
