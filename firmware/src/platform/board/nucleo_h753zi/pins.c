#include "platform/board/board_pins.h"
#include "platform/soc/stm32/pins.h"

void zf_board_pin_snapshot(zf_config_t *out)
{
	zf_stm32_pin_snapshot(out);
}
