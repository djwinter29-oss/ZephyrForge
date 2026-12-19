/**
 * @file backend.h
 * @brief Internal LED backend selected at build time.
 */
#ifndef ZEPHYRFORGE_LED_BACKEND_H
#define ZEPHYRFORGE_LED_BACKEND_H

#include <stdbool.h>
#include <stdint.h>

/** Initialize the selected driver and turn the LED off. */
int zf_led_backend_init(void);

/** Return true when value is representable by the selected LED. */
bool zf_led_backend_valid(uint8_t value);

/** Apply a validated state without blocking on application-level work. */
int zf_led_backend_write(uint8_t value);

#endif
