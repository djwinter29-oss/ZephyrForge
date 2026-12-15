#include <errno.h>
#include <string.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/ztest.h>

#include "platform/board.h"
#include "platform/sysclk.h"

uint32_t SystemCoreClock = 480000000u;
uint16_t zf_test_flash_size_kib = 2048u;
const char zf_test_ram[4096] = {0};
static uint8_t hardware_uid[12];
static ssize_t uid_length = sizeof(hardware_uid);

ssize_t z_impl_hwinfo_get_device_id(uint8_t *buffer, size_t length)
{
	memcpy(buffer, hardware_uid, MIN(length, sizeof(hardware_uid)));
	return uid_length;
}

int z_impl_hwinfo_get_reset_cause(uint32_t *cause)
{
	*cause = RESET_SOFTWARE;
	return 0;
}

int z_impl_hwinfo_clear_reset_cause(void)
{
	return 0;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	for (size_t i = 0; i < sizeof(hardware_uid); ++i) {
		hardware_uid[i] = i;
	}
	uid_length = sizeof(hardware_uid);
	SystemCoreClock = 480000000u;
	zf_test_flash_size_kib = 2048u;
}

ZTEST(stm32_board, test_full_uid_fingerprint_and_serial)
{
	const uint8_t expected[8] = {0xff, 0xf3, 0xa9, 0xbc, 0xdd, 0x37, 0x36, 0x3d};
	zf_identity_t identity;

	zf_board_init();
	zf_board_identity_snapshot(&identity);
	zassert_equal(identity.ram_total_bytes, 524288u);
	zassert_equal(identity.ram_reserved_bytes, sizeof(zf_test_ram));
	zassert_mem_equal(identity.uid, expected, sizeof(expected));
	zassert_equal(strcmp(zf_board_serial(), "FFF3A9BCDD37363D"), 0);
}

ZTEST(stm32_board, test_last_hardware_uid_word_changes_identity)
{
	uint8_t first[ZF_UID_SIZE];

	zf_board_init();
	memcpy(first, zf_board_uid(), sizeof(first));
	hardware_uid[11] ^= 1u;
	zf_board_init();
	zassert_not_equal(memcmp(first, zf_board_uid(), sizeof(first)), 0);
}

ZTEST(stm32_board, test_failed_and_short_reads_clear_previous_identity)
{
	const uint8_t zero[ZF_UID_SIZE] = {0};
	const ssize_t failures[] = {-EIO, sizeof(hardware_uid) - 1};

	for (size_t i = 0; i < ARRAY_SIZE(failures); ++i) {
		uid_length = sizeof(hardware_uid);
		zf_board_init();
		uid_length = failures[i];
		zf_board_init();
		zassert_mem_equal(zf_board_uid(), zero, sizeof(zero));
		zassert_equal(strcmp(zf_board_serial(), "0000000000000000"), 0);
	}
}

ZTEST(stm32_board, test_snapshot_preserves_gpio_ports_and_signal_order)
{
#if IS_ENABLED(CONFIG_SPI_SDHC)
	const uint8_t pins[] = {5, 21, 6, 62, 255, 255};
#else
	const uint8_t pins[] = {44, 50, 40, 41, 42, 43};
#endif
	zf_config_t config;

	zf_board_init();
	zf_board_config_snapshot(&config);
	zassert_equal(config.monitor_uart_index, 3);
	zassert_equal(config.monitor_uart_tx_gpio, 56);
	zassert_equal(config.monitor_uart_rx_gpio, 57);
	zassert_equal(config.card_detect_gpio, 98);
	zassert_mem_equal(config.storage_gpios, pins, sizeof(pins));
}

ZTEST(stm32_board, test_running_clock_and_fixed_profile_admission)
{
	zassert_equal(zf_sysclk_apply(0), 0);
	zassert_equal(zf_sysclk_apply(480), 0);
	zassert_equal(zf_sysclk_apply(80), -ENOTSUP);
	zassert_equal(zf_sysclk_hz(), 480000000u);
	SystemCoreClock = 96000000u;
	zassert_equal(zf_sysclk_hz(), 96000000u);
	zassert_equal(zf_sysclk_profile_from_mhz(0), ZF_SYSCLK_DEFAULT);
	zassert_true(zf_sysclk_profile_from_mhz(80) > ZF_SYSCLK_MAX_PROFILE);
}

ZTEST(stm32_board, test_flash_capacity_uses_factory_size_and_rejects_invalid_values)
{
	zf_memory_inventory_t memory = {0};

	zf_soc_memory_inventory(&memory);
	zassert_true(memory.flash_available);
	zassert_equal(memory.flash_total_bytes, 2048u * 1024u);
	zf_test_flash_size_kib = 512u;
	zf_soc_memory_inventory(&memory);
	zassert_equal(memory.flash_total_bytes, 512u * 1024u);
	zf_test_flash_size_kib = 0xFFFFu;
	zf_soc_memory_inventory(&memory);
	zassert_false(memory.flash_available);
	zassert_equal(memory.flash_total_bytes, 0);
	zf_test_flash_size_kib = 0;
	zf_soc_memory_inventory(&memory);
	zassert_false(memory.flash_available);
}

ZTEST_SUITE(stm32_board, NULL, NULL, before, NULL, NULL);
