/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZEPHYRFORGE_WIFI_STATION_SETTINGS_H
#define ZEPHYRFORGE_WIFI_STATION_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Perform one SSID settings I/O operation.
 * Caller holds the station lock; this helper owns no lifecycle synchronization or policy.
 * @param ssid SSID bytes; may be NULL only for an empty SSID.
 * @param length SSID length.
 * @param changed Receives whether the value changed.
 * @return Settings operation result.
 */
int zf_wifi_station_settings_set_ssid(const uint8_t *ssid, uint8_t length, bool *changed);

/**
 * @brief Perform one password settings I/O operation.
 * Caller holds the station lock; this helper owns no lifecycle synchronization or policy.
 * @param password Password bytes; may be NULL only for an empty password.
 * @param length Password length, zero or 8 through ZF_WIFI_PASSWORD_MAX.
 * @return Settings operation result.
 */
int zf_wifi_station_settings_set_password(const uint8_t *password, uint8_t length);

#endif
