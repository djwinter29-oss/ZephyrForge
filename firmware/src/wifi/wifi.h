/**
 * @file wifi.h
 * @brief Wi-Fi station: saved-network connection, candidate tests, scans and the Feature 12 Wi-Fi fields.
 *
 * Credential edits are shared by all targets; Wi-Fi-less images report the cached SSID without starting a radio.
 * Without Wi-Fi support, credential staging and cached-SSID status remain available, lifecycle polling is inert and
 * radio operations return -ENOTSUP.
 */
#ifndef ZEPHYRFORGE_WIFI_H
#define ZEPHYRFORGE_WIFI_H

#include <stdbool.h>
#include <stdint.h>

#include "protocol/report_codec.h"

/**
 * @brief Update the cached SSID, clearing its password and blocking automatic retries if it changes.
 * @param ssid SSID bytes; may be null only when length is zero.
 * @param length SSID byte length, at most ZF_SSID_MAX_BYTES.
 * @param changed Receives whether the accepted SSID differs from the previous one.
 * @return 0 on acceptance, -EINVAL on invalid input, or -EBUSY on settings contention.
 */
int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length, bool *changed);
/**
 * @brief Update the cached password and block automatic retries on acceptance.
 * @param password Password bytes; may be null only when length is zero.
 * @param length Password byte length, zero or 8 through ZF_WIFI_PASSWORD_MAX.
 * @return 0 on acceptance, -ENOENT for a nonempty password without an SSID, -EINVAL on invalid input,
 *         or -EBUSY on settings contention.
 */
int zf_wifi_set_password(const uint8_t *password, uint8_t length);
/**
 * @brief Reserve a generation for one admitted settings save/reload.
 * Every admitted transaction must call zf_wifi_settings_complete() exactly once, including work-submission failure.
 * Abandoning completion intentionally leaves automatic Wi-Fi retries blocked.
 */
uint16_t zf_wifi_settings_begin(void);
/**
 * @brief Reconcile automatic retries for an admitted settings transaction.
 * @param generation Generation returned by zf_wifi_settings_begin().
 * @param result Zero permits retries, an admitted failure blocks them; -EBUSY leaves policy unchanged.
 * Stale generations are ignored.
 */
void zf_wifi_settings_complete(uint16_t generation, int result);

/**
 * @brief Fill the Wi-Fi fields of a Feature 12 snapshot; caller holds the application lock.
 * @param status Non-NULL snapshot. The caller owns ble_state, flags, staged_state and fallback detail. The station
 *        replaces detail when Wi-Fi supplies a relevant terminal detail and fills wifi_state, SSID, IPv4 and scan fields.
 * @param configured Non-NULL output receiving whether a saved network is present.
 * @return Zero on success, -EINVAL for invalid output pointers, or -EBUSY if settings are unavailable. Outputs are
 *         unchanged on failure.
 */
int zf_wifi_status(zf_wireless_t *status, bool *configured);

/**
 * @brief Start the Wi-Fi state machine with saved-network joining enabled or disabled.
 * Radio initialization failures remain visible through later status and command results.
 */
void zf_wifi_init(bool enabled);
/** Advance connects, tests and scans; call from the main service loop. */
void zf_wifi_poll(void);
/**
 * @brief Return the earliest Wi-Fi timer needing service, including overdue timers.
 * @return Uptime timestamp in milliseconds, or INT64_MAX when no timer can advance the lifecycle.
 */
int64_t zf_wifi_next_deadline(void);

/** Point-in-time query: true while a candidate test is joining (Feature 12 wifi_state 4). */
bool zf_wifi_test_active(void);
/** Point-in-time query: true while a candidate test has joined and holds the link (Feature 12 wifi_state 5). */
bool zf_wifi_test_joined(void);
/** Point-in-time query: true while a scan or its timed-out driver request is still active. */
bool zf_wifi_scan_active(void);

/**
 * @brief Admit one candidate-network test using an immutable copy of the cached credential pair.
 * This does not replace saved-network ownership. Admission, join progress and the retained test result are exposed
 * through the Wi-Fi test state fields.
 * @return 0 on admission, -EINVAL for an empty SSID, -EAGAIN on settings contention,
 *         -EBUSY during a test, scan or connection cleanup, -ENODEV without an interface,
 *         or -ENOTSUP without Wi-Fi support.
 * Busy or invalid admission leaves the current result and generation unchanged. An absent interface retains a new
 * failed result. Progress and the retained outcome are reported through the test fields.
 */
int zf_wifi_test_start(void);
/** Drop any candidate test link and return to the saved network when Wi-Fi is enabled. */
void zf_wifi_test_cancel(void);

/**
 * @brief Admit one scan without overlapping an explicit join or another scan.
 * @return 0 on admission, -EBUSY during a test join, scan or connection cleanup,
 *         -ENODEV without an interface, or -ENOTSUP without Wi-Fi support.
 */
int zf_wifi_scan_start(void);
/**
 * @brief Copy one entry from a completed scan generation under one state lock.
 * @param generation Expected scan generation.
 * @param index Entry index.
 * @param ssid Non-NULL buffer receiving ZF_SSID_MAX_BYTES bytes.
 * @param ssid_length Non-NULL output receiving the SSID byte length.
 * @param rssi Non-NULL output receiving signal strength.
 * @param security Non-NULL output receiving the Feature 12 security mask.
 * @return 0 on success, -EBUSY while a scan is active, -ESTALE for an unavailable generation, or -EINVAL for invalid
 *         output pointers or an out-of-range index. Outputs are unchanged on failure.
 */
int zf_wifi_scan_entry(uint16_t generation, uint8_t index, uint8_t *ssid, uint8_t *ssid_length, int8_t *rssi,
		       uint8_t *security);

#endif
