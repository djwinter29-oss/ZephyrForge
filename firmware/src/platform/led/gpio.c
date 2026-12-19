#include "platform/led/backend.h"

#include <zephyr/device.h>
#include <zephyr/drivers/led.h>

#include <errno.h>

static const struct led_dt_spec led = LED_DT_SPEC_GET(DT_ALIAS(led0));

int zf_led_backend_init(void)
{
	return device_is_ready(led.dev) ? zf_led_backend_write(0) : -ENODEV;
}

bool zf_led_backend_valid(uint8_t value)
{
	return value <= 1;
}

int zf_led_backend_write(uint8_t value)
{
	return led_set_brightness_dt(&led, value ? LED_BRIGHTNESS_MAX : 0);
}
