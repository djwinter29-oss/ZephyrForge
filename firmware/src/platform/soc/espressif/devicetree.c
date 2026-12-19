#include "platform/soc/grouped_pins.h"
#include <zephyr/dt-bindings/pinctrl/esp-pinctrl-common.h>

void zf_soc_pin_snapshot(zf_config_t *out)
{
	zf_grouped_pin_snapshot(out, ESP32_PIN_NUM_SHIFT, ESP32_PIN_NUM_MASK);
}

uint32_t zf_soc_ram_bytes(void)
{
#if DT_NODE_EXISTS(DT_NODELABEL(sramhp))
	return DT_REG_SIZE(DT_NODELABEL(sramhp));
#else
	/* ESP32-S3 instruction, data and data-cache-capable blocks. */
	return DT_REG_SIZE(DT_NODELABEL(sram0)) + DT_REG_SIZE(DT_NODELABEL(sram1)) +
	       DT_REG_SIZE(DT_NODELABEL(sram2));
#endif
}
