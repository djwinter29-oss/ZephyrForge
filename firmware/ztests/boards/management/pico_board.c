#include <zephyr/ztest.h>
#include <zephyr/sys/crc.h>
#include "management/control.h"
#include "settings/settings.h"
#include "app/capabilities.h"
#include "protocol/report_codec.h"
#include "management/credential_stage.h"
#include "settings/settings_flash.h"
#include "fakes.h"

#include <errno.h>
#include <string.h>

/* Built with the Raspberry Pi Pico board definitions: RP2040 Pico, no LED, settings or radios.
 * The monitor UART console facts ride the config struct sampled from the devicetree. */

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int write_calls;

int zf_settings_flash_read(uint8_t *record, size_t size)
{
	memcpy(record, flash, size);
	return 0;
}

int zf_settings_flash_write(const uint8_t *record, size_t size)
{
	++write_calls;
	memcpy(flash, record, size);
	return 0;
}

void zf_app_lock(void)
{
}

void zf_app_unlock(void)
{
}

void zf_app_wakeup(void)
{
}

static void before(void *fixture)
{
	(void)fixture;
	reset_board_fakes();
	memset(flash, 0xFF, sizeof(flash));
	write_calls = 0;
	zf_settings_load();
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(0, zf_board_schedule_reboot_fake.call_count);
}

ZTEST_SUITE(pico_board, NULL, NULL, before, after, NULL);

ZTEST(pico_board, test_image_advertises_pico_without_led_settings_or_radios)
{
	zassert_equal(ZF_MCU_RP2040, ZF_MCU);
	zassert_equal(ZF_BOARD_PICO, ZF_BOARD_MODEL);
	zassert_equal(!IS_ENABLED(CONFIG_ZF_STORAGE) ? 0x02 :
			       IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? 0x32 : 0x12, ZF_CAPABILITIES);
	zassert_equal(0, ZF_RADIO_MASK);
}

ZTEST(pico_board, test_led_save_and_radio_opcodes_are_unsupported_without_touching_hardware)
{
	const uint8_t opcodes[] = {ZF_OP_LED, ZF_OP_SAVE, ZF_OP_STAGE_SSID, ZF_OP_STAGE_PASSWORD, ZF_OP_STAGE_KEY,
				   ZF_OP_TEST_WIFI, ZF_OP_CANCEL_TEST, ZF_OP_SCAN, ZF_OP_SCAN_ENTRY};

	for (size_t i = 0; i < sizeof(opcodes); i++) {
		uint8_t payload[ZF_CONTROL_SIZE] = {1, (uint8_t)(i + 1), opcodes[i]};
		uint8_t result[ZF_CONTROL_SIZE];

		zassert_true(zf_control_usb_set(payload, sizeof(payload), 0));
		zf_control_usb_get(result);
		zassert_equal(opcodes[i], result[2]);
		zassert_equal(ZF_STATUS_UNSUPPORTED, result[3]);
		zassert_equal(ZF_ERROR_CAPABILITY, result[4]);
	}
	zassert_equal(0, write_calls);
}

static void saved(int err)
{
	(void)err;
}

ZTEST(pico_board, test_settings_remain_readable_but_saving_is_not_built)
{
	uint32_t crc;

	memset(flash, 0, sizeof(flash));
	flash[0] = 0x45;
	flash[1] = 0x46;
	flash[2] = 0x43;
	flash[3] = 0x46;
	flash[4] = 1;
	flash[6] = ZF_SETTINGS_RECORD_SIZE;
	flash[8] = ZF_SYSCLK_80MHZ;
	crc = crc32_ieee(flash, 144);
	for (size_t i = 0; i < sizeof(crc); ++i) {
		flash[144 + i] = (uint8_t)(crc >> (8u * i));
	}
	zf_settings_load();
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_boot_sysclk());
	zassert_equal(-ENOTSUP, zf_settings_save_async(saved));
	zassert_equal(0, write_calls);
}
