#include "platform/soc/soc.h"
#include "platform/soc/uid.h"

#include <esp_flash.h>
#include <esp_private/esp_clk.h>
#include <string.h>
#if CONFIG_ESP_SPIRAM
#include <esp_psram.h>
#endif
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_board, LOG_LEVEL_INF);

#if CONFIG_ESP_SPIRAM
extern char _ext_ram_start[];
extern char _ext_ram_end[];
#endif

int zf_soc_read_uid(uint8_t uid[ZF_UID_SIZE])
{
	/* The six-byte eFuse base MAC is followed by two zero bytes. */
	memset(uid, 0, ZF_UID_SIZE);
	return zf_read_hardware_id(uid, 6);
}

uint32_t zf_sysclk_hz(void)
{
	return esp_clk_cpu_freq();
}

void zf_soc_memory_inventory(zf_memory_inventory_t *out)
{
#if CONFIG_ESP_SPIRAM
	out->psram_available = esp_psram_is_initialized();
	if (out->psram_available) {
		out->psram_total_bytes = esp_psram_get_size();
		out->psram_reserved_bytes = (uintptr_t)_ext_ram_end - (uintptr_t)_ext_ram_start;
	} else {
		LOG_ERR("PSRAM inventory unavailable: external RAM is not initialized");
	}
#endif
	int err = esp_flash_get_physical_size(esp_flash_default_chip, &out->flash_total_bytes);

	out->flash_available = err == ESP_OK;
	if (err != ESP_OK) {
		out->flash_total_bytes = 0;
		LOG_ERR("Module flash capacity read failed: %d", err);
	}
}
