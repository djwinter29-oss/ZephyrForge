/**
 * @file sysclk.h
 * @brief CPU clock reporting implemented per SoC family.
 */
#ifndef ZEPHYRFORGE_SYSCLK_H
#define ZEPHYRFORGE_SYSCLK_H

#include <stdint.h>

/** Running CPU clock in Hz; fixed-clock platforms report their build clock. */
uint32_t zf_sysclk_hz(void);

#endif
