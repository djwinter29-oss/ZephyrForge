#include "platform/board/board_pins.h"
#include "platform/board/grouped_pins.h"

#include <zephyr/dt-bindings/pinctrl/esp-pinctrl-common.h>

void zf_board_pin_snapshot(zf_config_t *out)
{
	zf_grouped_pin_snapshot(out, ESP32_PIN_NUM_SHIFT, ESP32_PIN_NUM_MASK);
}
