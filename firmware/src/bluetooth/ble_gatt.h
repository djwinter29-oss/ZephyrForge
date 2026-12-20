/**
 * @file ble_gatt.h
 * @brief Public Bluetooth LE service; Bluetooth-less images compile inline stubs that stay off.
 */
#ifndef ZEPHYRFORGE_BLE_GATT_H
#define ZEPHYRFORGE_BLE_GATT_H

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/util.h>
#include "protocol/management_protocol.h"

#if IS_ENABLED(CONFIG_ZF_BLUETOOTH)
/** Start Bluetooth when the saved switch is on. */
void zf_ble_gatt_init(bool enabled);
/** Current Report 12 ble_state value. */
uint8_t zf_ble_gatt_state(void);
/** True after a terminal Bluetooth start or advertising-lifecycle failure (no retry until reboot). */
bool zf_ble_gatt_failed(void);
#else
static inline void zf_ble_gatt_init(bool enabled)
{
	(void)enabled;
}

static inline uint8_t zf_ble_gatt_state(void)
{
	return ZF_BLE_OFF;
}

static inline bool zf_ble_gatt_failed(void)
{
	return false;
}
#endif

#endif
