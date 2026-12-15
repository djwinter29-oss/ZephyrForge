/* SPDX-License-Identifier: BSD-3-Clause */
#include "platform/sysclk.h"

#include <errno.h>
#include <esp_flash.h>
#include <esp_private/esp_clk.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

LOG_MODULE_REGISTER(zf_board, LOG_LEVEL_INF);

static int current_hz;
esp_flash_t *esp_flash_default_chip;

int esp_clk_cpu_freq(void)
{
	return current_hz;
}

int esp_flash_get_physical_size(esp_flash_t *chip, uint32_t *size)
{
	ARG_UNUSED(chip);
	ARG_UNUSED(size);
	zassert_unreachable("clock reporting must not read flash");
	return -EIO;
}

static int clock_init(const struct device *device)
{
	ARG_UNUSED(device);
	return -EIO;
}

DEVICE_DT_DEFINE(DT_NODELABEL(clock), clock_init, NULL, NULL, NULL, PRE_KERNEL_1, 0, NULL);

ZTEST(runtime, test_cpu_clock_does_not_publish_default_when_driver_is_unavailable)
{
	zassert_false(device_is_ready(DEVICE_DT_GET(DT_NODELABEL(clock))));
	zassert_equal(zf_sysclk_apply(80), -ENODEV);
	current_hz = 80000000;
	zassert_equal(zf_sysclk_hz(), current_hz);
	current_hz = 160000000;
	zassert_equal(zf_sysclk_hz(), current_hz);
}
