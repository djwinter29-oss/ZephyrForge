/**
 * @file control.h
 * @brief USB Feature 20 control dispatcher.
 *
 * Not thread-safe: callers serialize every call with the application lock.
 * Runtime credential edits and settings reload/save operations use this dispatcher's admission so a pending
 * operation excludes later edits and reloads until its result is published.
 */
#ifndef ZEPHYRFORGE_CONTROL_H
#define ZEPHYRFORGE_CONTROL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol/management_protocol.h"
#include "protocol/report_codec.h"

/** Initialize result slots, edit state and reboot reservation before transports start. */
void zf_control_init(void);

/** Handle a USB Feature 20 SET payload (report ID removed). Returns false for a rejected envelope. */
bool zf_control_usb_set(const uint8_t *payload, size_t size, int64_t now_ms);
void zf_control_usb_get(uint8_t out[ZF_CONTROL_SIZE]);

/**
 * @brief Reconcile an admitted Wi-Fi candidate test after its terminal state becomes visible.
 * @note Caller holds the recursive application lock.
 */
void zf_control_tick(int64_t now_ms);
/** Feature 12 edit flags and empty-field state; return -EBUSY with outputs unchanged if settings are busy. */
int zf_control_staging_status(uint8_t *flags, uint8_t *staged_state);

#endif
