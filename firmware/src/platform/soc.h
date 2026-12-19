/**
 * @file soc.h
 * @brief Hardware facts supplied by the build-selected SoC family.
 */
#ifndef ZEPHYRFORGE_SOC_H
#define ZEPHYRFORGE_SOC_H

#include "protocol/report_codec.h"

/** Fill the device identity, returning zero or a negative errno for an incomplete or failed read. */
int zf_soc_read_uid(uint8_t uid[ZF_UID_SIZE]);

/** Internal SRAM capacity in bytes, excluding external RAM. */
uint32_t zf_soc_ram_bytes(void);

/** Running CPU clock in Hz; fixed-clock platforms report their build clock. */
uint32_t zf_sysclk_hz(void);

/** Probe flash and external RAM capacity; unavailable parts keep their availability flag clear. */
void zf_soc_memory_inventory(zf_memory_inventory_t *out);

/** Initialize the configuration snapshot with the console and optional peripheral pin allocations. */
void zf_soc_pin_snapshot(zf_config_t *out);

#endif
