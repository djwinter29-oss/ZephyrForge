/**
 * @file settings.h
 * @brief ZephyrForge boot settings shared by supported firmware targets.
 *
 * One CRC-protected record in the `storage_partition` holds the
 * credentials. Setters change the RAM copy; zf_settings_save() writes it as one unit. Credential presence
 * determines which services start at boot; Wi-Fi reads cached credentials for each join attempt.
 *
 * Call zf_settings_load() before consumers start. One internal mutex protects RAM and complete flash operations.
 * Cache accesses are thread-only and nonblocking on contention. Reads copy data; no cache pointers are exposed.
 * Load and save perform blocking flash I/O after admission and must run outside the management loop.
 */

#ifndef ZEPHYRFORGE_SETTINGS_H
#define ZEPHYRFORGE_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol/management_protocol.h"
/** Maximum length-delimited Wi-Fi passphrase length in bytes. */
#define ZF_WIFI_PASSWORD_MAX 63u
/** Wi-Fi passphrase buffer size for consumers requiring a trailing NUL. */
#define ZF_WIFI_PASSWORD_SIZE (ZF_WIFI_PASSWORD_MAX + 1u)
/** Maximum Bluetooth credential length in bytes. */
#define ZF_BLE_KEY_MAX 63u
/** Serialized record size in bytes. */
#define ZF_SETTINGS_RECORD_SIZE 173u

/**
 * @brief Synchronously persist the current RAM settings as one record.
 *
 * Call in a thread where blocking is permitted, without other module locks. The mutex remains held through
 * writing and verification; other threads cannot read or change settings during that time. Any failure after
 * admission resets RAM to defaults. The single-copy write is not power-loss atomic; reboot belongs to management.
 * @param ssid_length Optional output receiving the saved SSID byte length; unchanged on failure.
 * @param key_length Optional output receiving the saved Bluetooth credential byte length; unchanged on failure.
 * @return 0 on success, -EBUSY on mutex contention (cache unchanged), otherwise a negative errno after
 * loading defaults. Flash-driver -EBUSY is mapped to -EIO.
 */
int zf_settings_save(uint8_t *ssid_length, uint8_t *key_length);
/**
 * @brief Load or reload the RAM copy from flash, discarding unsaved changes.
 *
 * An erased, invalid or unreadable record loads complete defaults. The mutex remains held through reading,
 * validation and publication. Call in a thread where blocking is permitted, without other module locks.
 * @return 0 on success or erased flash, -EBUSY if another thread owns the mutex (cache unchanged),
 * -EBADMSG for invalid flash, or a read error. A busy flash read returns -EIO after loading defaults.
 */
int zf_settings_load(void);

/**
 * @brief Copy related Wi-Fi values together; omit the password buffer for non-secret reads.
 * @param ssid Optional buffer receiving ZF_SSID_MAX_BYTES bytes, zero-padded.
 * @param ssid_length Optional output receiving the SSID byte length.
 * @param password Optional buffer receiving ZF_WIFI_PASSWORD_SIZE bytes, NUL-terminated and zero-padded.
 *                 Clear after use; never send stored password bytes to a host.
 * @param password_length Optional output receiving the password byte length.
 * @return 0 on success, -EBUSY if another thread owns the settings mutex.
 * All outputs are unchanged on failure.
 */
int zf_settings_read_wifi(uint8_t *ssid, uint8_t *ssid_length, char *password, uint8_t *password_length);
/**
 * @brief Replace the complete cached Wi-Fi pair under one mutex acquisition.
 * @param ssid Bytes to copy; may be null only when ssid_length is zero.
 * @param ssid_length SSID byte length, zero through ZF_SSID_MAX_BYTES.
 * @param password Passphrase bytes; may be null only when password_length is zero.
 * @param password_length Zero for an open network, otherwise 8-63 non-NUL bytes; requires a nonempty SSID.
 * @return false on mutex contention or invalid input; RAM is unchanged on rejection.
 */
bool zf_settings_write_wifi(const uint8_t *ssid, uint8_t ssid_length,
			    const uint8_t *password, uint8_t password_length);
/** @brief Clear the cached Wi-Fi pair only; return false on mutex contention without changing RAM. */
bool zf_settings_clear_wifi(void);

/**
 * @brief Copy the Bluetooth credential; omit the key buffer for a non-secret length-only read.
 * @param key Optional buffer receiving ZF_BLE_KEY_MAX bytes, zero-padded; clear after use and never send to a host.
 * @param length Optional output receiving the credential byte length. Both outputs are unchanged on failure.
 * @return 0 on success, -EBUSY if another thread owns the settings mutex.
 */
int zf_settings_read_ble_key(uint8_t *key, uint8_t *length);
/**
 * @brief Set or clear the opaque Bluetooth credential in RAM.
 * @param key Bytes to copy; may be null only when length is zero.
 * @param length Byte length, zero through ZF_BLE_KEY_MAX.
 * @return false on mutex contention or invalid input; RAM is unchanged on rejection.
 */
bool zf_settings_set_ble_key(const uint8_t *key, uint8_t length);

#endif
