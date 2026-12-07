/**
 * @file capabilities.h
 * @brief Board and module capabilities advertised by the selected firmware image.
 */
#ifndef ZEPHYRFORGE_CAPABILITIES_H
#define ZEPHYRFORGE_CAPABILITIES_H

#include <zephyr/sys/util.h>
#include "protocol/report_codec.h"
#include "storage/storage.h"

/* The build defines ZF_MCU and ZF_BOARD_MODEL for the selected board. */
/** ZF_WIRELESS_* radios built into this image. */
#define ZF_RADIO_MASK ((IS_ENABLED(CONFIG_ZF_WIFI) ? ZF_WIRELESS_WIFI : 0u) | \
		       (IS_ENABLED(CONFIG_ZF_BLUETOOTH) ? ZF_WIRELESS_BLE : 0u))
/** ZF_SHELL_* diagnostic shells built into this image. */
#define ZF_SHELL_MASK ((IS_ENABLED(CONFIG_ZF_SSH_SHELL) ? ZF_SHELL_SSH : 0u) | \
		       (IS_ENABLED(CONFIG_ZF_UART_SHELL) ? ZF_SHELL_UART : 0u))
/* Without settings-save there is no way to enable a shell later, so every built shell always starts. */
#define ZF_SHELL_SETTABLE (IS_ENABLED(CONFIG_ZF_SETTINGS_SAVE) ? ZF_SHELL_MASK : 0u)
#define ZF_CAP_STORAGE (IS_ENABLED(CONFIG_ZF_STORAGE) ? (IS_ENABLED(CONFIG_SPI_SDHC) ? ZF_CAP_SPI : ZF_CAP_SDMMC) : 0u)
/* Runtime: a USB disk proxy that failed to register leaves HID management without mass storage. */
#define ZF_MSC_CAP (zf_storage_msc_available() ? ZF_CAP_MSC : 0u)
#define ZF_SETTINGS_CAP (IS_ENABLED(CONFIG_ZF_SETTINGS_SAVE) ? ZF_CAP_SETTINGS : 0u)
#define ZF_BOARD_CAPS (ZF_SETTINGS_CAP | (IS_ENABLED(CONFIG_ZF_LED) ? ZF_CAP_LED : 0u) | \
		       (ZF_RADIO_MASK != 0 ? ZF_CAP_WIRELESS : 0u))
#define ZF_CAPABILITIES (ZF_BOARD_CAPS | ZF_CAP_REBOOT | ZF_CAP_STORAGE | ZF_MSC_CAP | \
			 (IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? ZF_CAP_BENCHMARK : 0u))

#endif
