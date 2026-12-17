#include <zephyr/ztest.h>
#include <zephyr/sys/crc.h>
#include "management/control.h"
#include "settings/settings.h"
#include "app/runtime.h"
#include "app/capabilities.h"
#include "protocol/report_codec.h"
#include "management/credential_stage.h"
#include "../../settings_work_fake.h"
#include <zephyr/storage/flash_map.h>
#include "fakes.h"

#include <string.h>

/* Built with the Raspberry Pi Pico board definitions: RP2040 Pico, no LED or radios.
 * The monitor UART console facts ride the config struct sampled from the devicetree. */

static uint8_t flash[ZF_SETTINGS_RECORD_SIZE];
static int write_calls;

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	memcpy(record, flash, size);
	return 0;
}

static int flash_write(const void *record, size_t size)
{
	zassert_true(size >= sizeof(flash));
	++write_calls;
	memcpy(flash, record, sizeof(flash));
	return 0;
}

int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size)
{
	zassert_equal(PARTITION_ID(storage_partition), partition);
	zassert_equal(0, offset);
	return flash_write(record, size);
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
	extern void zf_test_settings_reboot(void);

	(void)fixture;
	reset_board_fakes();
	memset(flash, 0xFF, sizeof(flash));
	write_calls = 0;
	zf_test_settings_reboot();
	zf_settings_load();
	zf_control_init();
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(0, zf_board_schedule_reboot_fake.call_count);
}

ZTEST_SUITE(pico_board, NULL, NULL, before, after, NULL);

ZTEST(pico_board, test_image_advertises_pico_with_settings_but_no_led_or_radios)
{
	zassert_equal(ZF_MCU_RP2040, ZF_MCU);
	zassert_equal(ZF_BOARD_PICO, ZF_BOARD_MODEL);
	zassert_equal(!IS_ENABLED(CONFIG_ZF_STORAGE) ? 0x06 :
			       IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) ? 0x36 : 0x16, ZF_CAPABILITIES);
	zassert_equal(0, ZF_RADIO_MASK);
}

ZTEST(pico_board, test_led_and_radio_opcodes_are_unsupported_without_touching_hardware)
{
	const uint8_t opcodes[] = {ZF_OP_LED, ZF_OP_STAGE_SSID, ZF_OP_STAGE_PASSWORD, ZF_OP_STAGE_KEY,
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

ZTEST(pico_board, test_settings_can_be_loaded_saved_and_reloaded)
{
	extern void zf_test_settings_reboot(void);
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
	zf_test_settings_reboot();
	zf_settings_load();
	zassert_equal(ZF_SYSCLK_80MHZ, zf_settings_boot_sysclk());
	zassert_true(zf_settings_set_sysclk(ZF_SYSCLK_DEFAULT));
	zassert_equal(0, zf_settings_save());
	zassert_equal(1, write_calls);
	zf_test_settings_reboot();
	zf_settings_load();
	zassert_equal(ZF_SYSCLK_DEFAULT, zf_settings_boot_sysclk());
}
