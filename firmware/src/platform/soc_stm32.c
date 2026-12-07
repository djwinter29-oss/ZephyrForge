/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright (c) 2026 Ji Dong
 */

#include "platform/board.h"
#include "platform/sysclk.h"

#include <errno.h>
#include <soc.h>
#include <stm32_ll_utils.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_board, LOG_LEVEL_INF);

#define BUILD_CLOCK_HZ DT_PROP(DT_NODELABEL(rcc), clock_frequency)

int zf_sysclk_apply(uint16_t mhz)
{
	return mhz == 0 || mhz * 1000000u == BUILD_CLOCK_HZ ? 0 : -ENOTSUP;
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
