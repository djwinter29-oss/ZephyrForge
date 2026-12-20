/* SPDX-License-Identifier: BSD-3-Clause */
#include "platform/soc/soc.h"

#include <errno.h>
#include <esp_flash.h>
#include <esp_private/esp_clk.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

LOG_MODULE_REGISTER(zf_board, LOG_LEVEL_INF);

static int current_hz;
esp_flash_t *esp_flash_default_chip;

ssize_t z_impl_hwinfo_get_device_id(uint8_t *buffer, size_t length)
{
	const uint8_t mac[] = {0x02, 0x12, 0x34, 0x56, 0x78, 0x9a};

	zassert_equal(length, sizeof(mac));
	memcpy(buffer, mac, sizeof(mac));
	return sizeof(mac);
}

ZTEST(runtime, test_espressif_identity_zero_pads_the_base_mac)
{
	const uint8_t expected[ZF_UID_SIZE] = {0x02, 0x12, 0x34, 0x56, 0x78, 0x9a, 0, 0};
	uint8_t uid[ZF_UID_SIZE];

	memset(uid, 0xff, sizeof(uid));
	zassert_ok(zf_soc_read_uid(uid));
	zassert_mem_equal(uid, expected, sizeof(uid));
}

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
	current_hz = 80000000;
	zassert_equal(zf_sysclk_hz(), current_hz);
	current_hz = 160000000;
	zassert_equal(zf_sysclk_hz(), current_hz);
}
