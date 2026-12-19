/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright (c) 2026 Ji Dong
 */

#include "platform/led.h"
#include "platform/led/backend.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(zf_led, LOG_LEVEL_INF);

K_MUTEX_DEFINE(led_lock);
static uint8_t current_colour;
static uint8_t requested_colour;
static bool available;
static bool pending;

static void led_worker(struct k_work *work)
{
	uint8_t colour;
	int err;

	ARG_UNUSED(work);
	k_mutex_lock(&led_lock, K_FOREVER);
	colour = requested_colour;
	k_mutex_unlock(&led_lock);
	err = zf_led_backend_write(colour);
	if (err != 0) {
		LOG_ERR("LED update failed: %d", err);
	}
	k_mutex_lock(&led_lock, K_FOREVER);
	available = err == 0;
	if (available) {
		current_colour = colour;
	}
	pending = false;
	k_mutex_unlock(&led_lock);
}

K_WORK_DEFINE(led_work, led_worker);

void zf_led_init(void)
{
	int err = zf_led_backend_init();

	if (err != 0) {
		LOG_ERR("LED initialization failed: %d", err);
	}
	k_mutex_lock(&led_lock, K_FOREVER);
	available = err == 0;
	current_colour = 0;
	k_mutex_unlock(&led_lock);
}

int zf_led_request(uint8_t colour)
{
	int err = 0;

	k_mutex_lock(&led_lock, K_FOREVER);
	if (!zf_led_backend_valid(colour)) {
		err = -EINVAL;
	} else if (!available) {
		err = -ENODEV;
	} else if (pending) {
		err = -EBUSY;
	} else {
		requested_colour = colour;
		pending = true;
		err = k_work_submit(&led_work);
		if (err < 0) {
			pending = false;
			LOG_ERR("LED queue failed: %d", err);
		} else {
			err = 0;
		}
	}
	k_mutex_unlock(&led_lock);
	return err;
}

void zf_led_status(uint8_t *colour, bool *ready)
{
	k_mutex_lock(&led_lock, K_FOREVER);
	*colour = available ? current_colour : 0;
	*ready = available;
	k_mutex_unlock(&led_lock);
}
