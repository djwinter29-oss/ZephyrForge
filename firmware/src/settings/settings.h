/**
 * @file settings.h
 * @brief ZephyrForge boot settings shared by supported firmware targets.
 *
 * One CRC-protected record in the `storage_partition` holds the
 * credentials. Setters change the RAM copy; zf_settings_save() writes it as one unit. Credential presence
 * determines which services start at boot; Wi-Fi reads cached credentials for each join attempt.
 *
 * Call zf_settings_load() before other threads use settings. Afterwards, mutable-cache getters and setters
 * require the application lock. Borrowed pointers must not be used after releasing the lock. Load and save
 * acquire the lock themselves; call them without holding it.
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
 * @brief Load or reload the RAM copy from flash, discarding unsaved changes.
 *
 * An erased, invalid or unreadable record loads complete defaults. Call without the application lock,
 * in a thread where blocking is permitted.
 * @return 0 on success or erased flash, -EBUSY if another operation owns flash I/O (cache unchanged),
 * -EBADMSG for invalid flash, or a read error. A busy flash read returns -EIO after loading defaults.
 */
int zf_settings_load(void);
/**
 * @brief Synchronously persist the current RAM settings as one record.
 *
 * The caller must not hold the application lock. During flash I/O setters reject changes and readers see the
 * current RAM settings. If another settings operation owns flash I/O, admission returns -EBUSY without
 * changing the cache. Any failure after admission resets the RAM settings to defaults, including flash-driver
 * errors. The single-copy write is not power-loss atomic.
 * @return 0 on success, otherwise a negative errno.
 */
int zf_settings_save(void);

/**
 * @brief Borrow the current opaque SSID while holding the application lock.
 * @param length Receives the byte length.
 * @return SSID bytes, or NULL when absent.
 */
const uint8_t *zf_settings_wifi_ssid(uint8_t *length);
/**
 * @brief Set an opaque SSID in RAM without text conversion.
 * @param ssid Bytes to copy; may be null only when length is zero.
 * @param length Byte length, zero through ZF_SSID_MAX_BYTES; changing the SSID also clears the password.
 * @return false during save or load, or for invalid input; the caller must hold the application lock.
 */
bool zf_settings_set_wifi_ssid_bytes(const uint8_t *ssid, uint8_t length);
/**
 * @brief Borrow the current Wi-Fi passphrase while holding the application lock.
 * @param length Receives the byte length.
 * @return Passphrase bytes, not necessarily NUL-terminated, or NULL for an open network.
 */
const uint8_t *zf_settings_wifi_password(uint8_t *length);
/**
 * @brief Set a passphrase in RAM; empty clears it, otherwise it must be 8-63 non-NUL bytes.
 * @param password Bytes to copy; may be null only when length is zero.
 * @param length Byte length.
 * @return false during flash I/O or for an invalid passphrase; the caller must hold the application lock.
 */
bool zf_settings_set_wifi_password(const uint8_t *password, uint8_t length);
/**
 * @brief Whether automatic Wi-Fi joins must wait; caller holds the application lock.
 *
 * Latched by SSID changes, accepted password edits, defaults resets and failed flash I/O. Only a successful
 * load or save clears it; restoring previous values manually does not.
 */
bool zf_settings_wifi_retry_blocked(void);
/**
 * @brief Borrow the Bluetooth credential while holding the application lock.
 * @param length Receives the byte length.
 * @return Credential bytes, or NULL when absent.
 */
const uint8_t *zf_settings_ble_key(uint8_t *length);
/**
 * @brief Set or clear the opaque Bluetooth credential in RAM.
 * @param key Bytes to copy; may be null only when length is zero.
 * @param length Byte length, zero through ZF_BLE_KEY_MAX.
 * @return false during flash I/O or for invalid input; the caller must hold the application lock.
 */
bool zf_settings_set_ble_key(const uint8_t *key, uint8_t length);

/** @brief Reset the RAM copy to defaults with the application lock held. Returns false during flash I/O. */
bool zf_settings_reset_defaults(void);

#endif
