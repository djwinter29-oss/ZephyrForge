#include "platform/led/backend.h"

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/led_strip.h>

#include <errno.h>

static const struct device *const strip = DEVICE_DT_GET(DT_NODELABEL(zephyrforge_led));

static int transmit(uint8_t colour)
{
	struct led_rgb pixel = {
		.r = colour & 1u ? 16 : 0,
		.g = colour & 2u ? 16 : 0,
		.b = colour & 4u ? 16 : 0,
	};

	return led_strip_update_rgb(strip, &pixel, 1);
}

int zf_led_backend_init(void)
{
	int err;

	if (!device_is_ready(strip)) {
		return -ENODEV;
	}
	err = transmit(0);
	/* The first SPI transfer configures MOSI; clear again after its reset/latch interval. */
	return err ? err : transmit(0);
}

bool zf_led_backend_valid(uint8_t value)
{
	return value <= 7;
}

int zf_led_backend_write(uint8_t value)
{
	return transmit(value);
}
