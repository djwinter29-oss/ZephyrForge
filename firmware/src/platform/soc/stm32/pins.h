/**
 * @file pins.h
 * @brief STM32 pin decoding shared by STM32 boards.
 */
#ifndef ZEPHYRFORGE_STM32_PINS_H
#define ZEPHYRFORGE_STM32_PINS_H

#include "protocol/report_codec.h"

/** Decode the board's STM32 pinctrl and GPIO properties into report-order pin numbers. */
void zf_stm32_pin_snapshot(zf_config_t *out);

#endif
