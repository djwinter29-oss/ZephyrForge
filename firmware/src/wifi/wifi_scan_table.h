/**
 * @file wifi_scan_table.h
 * @brief Bounded Wi-Fi scan table keeping the strongest result per SSID, independent of Zephyr.
 *
 * The table holds results for one scan generation. Callers must serialize all access. Entry copies returned by get()
 * remain stable across later table mutations. Entries are ordered by descending RSSI; equal RSSIs keep the order in
 * which entries reached that strength.
 */
#ifndef ZEPHYRFORGE_WIFI_SCAN_TABLE_H
#define ZEPHYRFORGE_WIFI_SCAN_TABLE_H

#include <stdint.h>

#include "platform/settings.h"
#include "protocol/management_protocol.h"

/** Maximum distinct SSIDs retained and exposed by the current management scan-result flow. */
#define ZF_WIFI_SCAN_TABLE_MAX 18u

/** One collected scan result. */
typedef struct {
	uint8_t ssid[ZF_SSID_MAX_BYTES]; /**< Raw SSID bytes, zero-padded. */
	uint8_t ssid_length; /**< SSID length, 1..ZF_SSID_MAX_BYTES. */
	int8_t rssi; /**< Signal strength used for eviction and ordering. */
	uint8_t security; /**< Feature 12 security bitmask. */
} zf_wifi_scan_entry_t;

/** @brief Clear the scan table before a new scan or after a failed scan. */
void zf_wifi_scan_table_reset(void);

/** @brief Return the number of valid entries. @return Valid entry count. */
uint8_t zf_wifi_scan_table_count(void);

/**
 * @brief Copy one valid scan entry.
 * @param index Entry index, less than zf_wifi_scan_table_count().
 * @param out Receives a copy which remains stable across later table mutations.
 * @return Zero on success, or -EINVAL for a NULL output or out-of-range index.
 */
int zf_wifi_scan_table_get(uint8_t index, zf_wifi_scan_entry_t *out);

/**
 * @brief Record one driver result; ignores empty SSIDs and equal or weaker duplicates.
 * @param ssid Raw SSID bytes; non-null when ssid_length is nonzero.
 * @param ssid_length Driver-reported SSID length.
 * @param rssi Driver RSSI, clamped to int8_t.
 * @param security Feature 12 security bitmask.
 *
 * SSIDs longer than ZF_SSID_MAX_BYTES are rejected. A stronger duplicate replaces both RSSI and security;
 * security is not merged across observations. When the table is full, the result replaces the first weakest
 * entry only if its clamped RSSI is stronger.
 * @return 0 when the result is accepted or ignored, or -EINVAL for invalid input. The table is unchanged on error.
 */
int zf_wifi_scan_table_add(const uint8_t *ssid, uint8_t ssid_length, int rssi, uint8_t security);

#endif
