/**
 * @file board_pins.h
 * @brief Devicetree pin facts supplied by the build-selected board.
 */
#ifndef ZEPHYRFORGE_BOARD_PINS_H
#define ZEPHYRFORGE_BOARD_PINS_H

#include "protocol/report_codec.h"

/** Fill console and peripheral pin facts for the selected board. */
void zf_board_pin_snapshot(zf_config_t *out);

#endif
