/**
 * @file settings.h
 * @brief ZephyrForge boot settings shared by supported firmware targets.
 *
 * One CRC-protected record in the `storage_partition` holds the
 * system clock profile, radio switches and credentials. Setters change the RAM copy; zf_settings_save() writes it
 * as one unit. Clock and radio switches apply at the next boot; Wi-Fi reads cached credentials for each join attempt.
 *
 * Call zf_settings_load() once before other threads use settings. Afterwards, mutable-cache getters and setters
 * require the application lock. Boot getters are immutable and may be read without it. Save and discard acquire
 * that lock themselves; call them without holding it.
 */

#ifndef ZEPHYRFORGE_SETTINGS_H
#define ZEPHYRFORGE_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "platform/sysclk.h"
#include "protocol/report_codec.h"
/** NUL-terminated Wi-Fi passphrase storage size, including its terminator. */
#define ZF_WIFI_PASSWORD_SIZE 64u
/** Control key size in bytes. */
#define ZF_BLE_KEY_SIZE 32u
/** Serialized record size in bytes. */
#define ZF_SETTINGS_RECORD_SIZE 148u

/** Result of the flash load at boot. */
typedef enum {
	ZF_SETTINGS_NOT_LOADED = 0, /**< zf_settings_load() has not run; defaults are in use. */
	ZF_SETTINGS_DEFAULTS = ZF_SETTINGS_HEALTH_ERASED, /**< Flash was erased; defaults were loaded. */
	ZF_SETTINGS_SAVED = ZF_SETTINGS_HEALTH_SAVED, /**< A valid saved record was loaded. */
	ZF_SETTINGS_READ_ERROR = ZF_SETTINGS_HEALTH_READ_ERROR, /**< Flash read failed; defaults were loaded. */
	ZF_SETTINGS_INVALID = ZF_SETTINGS_HEALTH_INVALID, /**< A non-erased invalid record was read; defaults were loaded. */
} zf_settings_source_t;

/**
 * @brief Read and validate the saved record, replacing the RAM copy and the boot snapshot.
 *
 * An erased, invalid or unreadable record loads complete defaults: every radio allowed, the build clock, and no
 * credentials. Boot never depends on flash succeeding.
 */
void zf_settings_load(void);
/** @brief Report the source established at boot, unchanged by later save or discard. */
zf_settings_source_t zf_settings_boot_source(void);

/** @brief Return the current RAM CPU clock profile. */
zf_sysclk_profile_t zf_settings_sysclk(void);
/**
 * @brief Set the CPU clock profile in RAM; persist with zf_settings_save(), applied at the next boot.
 * @return false (configuration unchanged) during save or discard, or for an unknown profile.
 */
bool zf_settings_set_sysclk(zf_sysclk_profile_t profile);
/** @brief Return the CPU clock profile requested at boot, whether or not applying it succeeded. */
zf_sysclk_profile_t zf_settings_boot_sysclk(void);

/** @brief Return the current RAM ZF_WIRELESS_* radios. */
uint8_t zf_settings_radios(void);
/**
 * @brief Set the ZF_WIRELESS_* radio switches in RAM; persist with zf_settings_save(), applied at the next boot.
 * @return false (configuration unchanged) during save or discard, or for unknown bits.
 */
bool zf_settings_set_radios(uint8_t radios);
/** @brief Return the radio policy requested at boot, whether or not initialization succeeded. */
uint8_t zf_settings_boot_radios(void);

/**
 * @brief Copy the current opaque SSID, zero padded to ZF_SSID_MAX_BYTES.
 * @return Current byte length, including embedded zero bytes.
 */
uint8_t zf_settings_wifi_ssid_bytes(uint8_t ssid[ZF_SSID_MAX_BYTES]);
/**
 * @brief Set an opaque SSID in RAM without text conversion.
 * @param ssid Bytes to copy; may be null only when length is zero.
 * @param length Byte length, zero through ZF_SSID_MAX_BYTES.
 * @return false during save or discard, or for invalid input.
 */
bool zf_settings_set_wifi_ssid_bytes(const uint8_t *ssid, uint8_t length);
/** @brief Copy the current passphrase; never expose it in a host report. */
void zf_settings_wifi_password(char password[ZF_WIFI_PASSWORD_SIZE]);
/**
 * @brief Set a passphrase in RAM; empty clears it, otherwise it must be 8-63 non-NUL bytes (UTF-8 is accepted).
 * @return false during save or discard, or for null or an invalid passphrase.
 */
bool zf_settings_set_wifi_password(const char *password);
/** @brief Set a raw Control key, including all-zero bytes; null clears it. Returns false during flash I/O. */
bool zf_settings_set_ble_key(const uint8_t key[ZF_BLE_KEY_SIZE]);
/** @brief Return whether a Control key is set in RAM. */
bool zf_settings_ble_key_configured(void);

/** @brief Reset the RAM copy to defaults with the application lock held. Returns false during flash I/O. */
bool zf_settings_reset_defaults(void);

/**
 * @brief Synchronously persist the current RAM settings as one record.
 *
 * The caller must not hold the application lock. During flash I/O setters reject changes and readers see the
 * current RAM settings. A failed write resets the RAM settings to defaults. The single-copy write is not
 * power-loss atomic.
 * @return 0 on success, otherwise a negative errno.
 */
int zf_settings_save(void);
/**
 * @brief Reload the configuration from flash without holding the application lock.
 * Defaults are used for invalid or unreadable records; the boot snapshot is unchanged.
 * @return 0 on success or erased flash, -EBUSY during flash I/O, -EBADMSG for an invalid record, or a read error.
 */
int zf_settings_discard(void);

#endif
