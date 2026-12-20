#include "platform/board/board_pins.h"
#include "platform/board/grouped_pins.h"

#include <zephyr/dt-bindings/pinctrl/rpi-pico-pinctrl-common.h>

void zf_board_pin_snapshot(zf_config_t *out)
{
	zf_grouped_pin_snapshot(out, RP2_PIN_NUM_POS, RP2_PIN_NUM_MASK);
}
