/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright (c) 2026 Ji Dong
 */

#include "crypto/sha256.h"
#include "platform/soc/soc.h"
#include "platform/soc/uid.h"

#include <soc.h>
#include <stm32_ll_utils.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_board, LOG_LEVEL_INF);

int zf_soc_read_uid(uint8_t uid[ZF_UID_SIZE])
{
	uint8_t source[12];
	uint8_t digest[ZF_SHA256_SIZE];
	zf_sha256_t hash;
	int err = zf_read_hardware_id(source, sizeof(source));

	if (err) {
		return err;
	}
	/* All 96 UID bits contribute; truncating the hardware ID can identify a wafer rather than a die. */
	zf_sha256_init(&hash);
	zf_sha256_update(&hash, source, sizeof(source));
	zf_sha256_final(&hash, digest);
	memcpy(uid, digest, ZF_UID_SIZE);
	return 0;
}

uint32_t zf_soc_ram_bytes(void)
{
	return DT_REG_SIZE(DT_CHOSEN(zephyr_sram));
}

uint32_t zf_sysclk_hz(void)
{
	return SystemCoreClock;
}

void zf_soc_memory_inventory(zf_memory_inventory_t *out)
{
	uint32_t size_kib = LL_GetFlashSize();

	out->flash_available = size_kib != 0 && size_kib != 0xFFFFu;
	out->flash_total_bytes = out->flash_available ? size_kib * 1024u : 0;
	if (!out->flash_available) {
		LOG_ERR("Internal flash capacity unavailable: %u", size_kib);
	}
}
