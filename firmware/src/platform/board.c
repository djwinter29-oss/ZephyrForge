#include "platform/board.h"
#include <zephyr/sys/util.h>
#include "protocol/report_codec.h"

#include <errno.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/linker-defs.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

#ifdef CONFIG_SOC_FAMILY_RPI_PICO
#include <zephyr/dt-bindings/pinctrl/rpi-pico-pinctrl-common.h>

#define RAM_TOTAL_BYTES DT_REG_SIZE(DT_CHOSEN(zephyr_sram))
/* Report 1 UID: the eight-byte unique ID of the board flash. */
#define UID_SOURCE_SIZE ZF_UID_SIZE
#define PIN_FROM_MUX(mux) (((mux) >> RP2_PIN_NUM_POS) & RP2_PIN_NUM_MASK)
#elif defined(CONFIG_SOC_FAMILY_STM32)
#include <zephyr/dt-bindings/pinctrl/stm32-pinctrl.h>
#include "transport/sha256.h"

#define RAM_TOTAL_BYTES DT_REG_SIZE(DT_CHOSEN(zephyr_sram))
#define UID_SOURCE_SIZE 12u
#define PIN_FROM_MUX(mux) ((((mux) >> STM32_PORT_SHIFT) & STM32_PORT_MASK) * 16u + \
			   (((mux) >> STM32_LINE_SHIFT) & STM32_LINE_MASK))
#else
#include <zephyr/dt-bindings/pinctrl/esp-pinctrl-common.h>

#if DT_NODE_EXISTS(DT_NODELABEL(sramhp))
#define RAM_TOTAL_BYTES DT_REG_SIZE(DT_NODELABEL(sramhp))
#else
/* ESP32-S3 internal SRAM: the instruction, data and data-cache-capable blocks. */
#define RAM_TOTAL_BYTES (DT_REG_SIZE(DT_NODELABEL(sram0)) + DT_REG_SIZE(DT_NODELABEL(sram1)) + \
			 DT_REG_SIZE(DT_NODELABEL(sram2)))
#endif
/* Report 1 UID prefix: the six-byte eFuse base MAC; the remaining UID bytes stay zero. */
#define UID_SOURCE_SIZE 6u
#define PIN_FROM_MUX(mux) ((mux) & ESP32_PIN_NUM_MASK)
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE)
#define SD_PINCTRL DT_PHANDLE_BY_IDX(DT_ALIAS(zephyrforge_sd), pinctrl_0, 0)
#define SD_SPI_PINCTRL DT_PHANDLE_BY_IDX(DT_PARENT(DT_ALIAS(zephyrforge_sd)), pinctrl_0, 0)
#endif
#define GPIO_FROM_MUX(node, index) PIN_FROM_MUX(DT_PROP_BY_IDX(node, pinmux, index))
#if defined(CONFIG_SOC_FAMILY_STM32)
#define GPIO_FROM_PINCTRL(node, index) PIN_FROM_MUX(DT_PROP(DT_PHANDLE_BY_IDX(node, pinctrl_0, index), pinmux))
#define GPIO_FROM_SPEC(node, prop) \
	(((DT_REG_ADDR(DT_GPIO_CTLR(node, prop)) - DT_REG_ADDR(DT_NODELABEL(gpioa))) / 0x400u) * 16u + \
	 DT_GPIO_PIN(node, prop))
#else
#define GPIO_FROM_SPEC(node, prop) DT_GPIO_PIN(node, prop)
#endif

/* Report 2 uses the chosen console's controller and driver pinctrl allocation. */
#define CONSOLE_NODE DT_CHOSEN(zephyr_console)
#define CONSOLE_PINCTRL DT_PHANDLE_BY_IDX(CONSOLE_NODE, pinctrl_0, 0)
#if defined(CONFIG_SOC_FAMILY_STM32)
#if DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(usart2))
#define CONSOLE_UART_INDEX 2u
#elif DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(usart3))
#define CONSOLE_UART_INDEX 3u
#else
#define CONSOLE_UART_INDEX ZF_GPIO_UNASSIGNED
#endif
#elif DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(uart0))
#define CONSOLE_UART_INDEX 0u
#elif DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(uart1))
#define CONSOLE_UART_INDEX 1u
#else
#define CONSOLE_UART_INDEX ZF_GPIO_UNASSIGNED
#endif

LOG_MODULE_REGISTER(zf_board, LOG_LEVEL_INF);

static uint8_t uid[ZF_UID_SIZE];
static char serial[2 * ZF_UID_SIZE + 1];
static uint8_t reset_cause;
static zf_memory_inventory_t memory_inventory;

void zf_board_init(void)
{
	uint8_t source[UID_SOURCE_SIZE] = {0};
	uint32_t cause = 0;
	ssize_t length = hwinfo_get_device_id(source, sizeof(source));

	if (length != (ssize_t)sizeof(source)) {
		memset(uid, 0, sizeof(uid));
		LOG_ERR("Hardware identity read failed or incomplete: %d", (int)length);
	} else {
#if defined(CONFIG_SOC_FAMILY_STM32)
		uint8_t digest[ZF_SHA256_SIZE];
		zf_sha256_t hash;

		/* All 96 UID bits contribute; truncating the hardware ID can identify a wafer rather than a die. */
		zf_sha256_init(&hash);
		zf_sha256_update(&hash, source, sizeof(source));
		zf_sha256_final(&hash, digest);
		memcpy(uid, digest, sizeof(uid));
#else
		memcpy(uid, source, sizeof(source));
#endif
	}
	zf_report_uid_hex(uid, serial);
	if (hwinfo_get_reset_cause(&cause) == 0) {
		reset_cause = zf_report_reset_cause(cause);
		(void)hwinfo_clear_reset_cause();
	}
	zf_soc_memory_inventory(&memory_inventory);
}

const uint8_t *zf_board_uid(void)
{
	return uid;
}

const char *zf_board_serial(void)
{
	return serial;
}

void zf_board_identity_snapshot(zf_identity_t *out)
{
	*out = (zf_identity_t){
		.ram_total_bytes = RAM_TOTAL_BYTES,
		.ram_reserved_bytes = (uint32_t)((uintptr_t)_image_ram_end - (uintptr_t)_image_ram_start),
	};

	memcpy(out->uid, uid, sizeof(uid));
}

void zf_board_memory_snapshot(zf_memory_inventory_t *out)
{
	*out = memory_inventory;
}

void zf_board_config_snapshot(zf_config_t *out)
{
	*out = (zf_config_t){
		.reset_cause = reset_cause,
		.monitor_uart_index = CONSOLE_UART_INDEX,
#if defined(CONFIG_SOC_FAMILY_STM32)
		.monitor_uart_tx_gpio = GPIO_FROM_PINCTRL(CONSOLE_NODE, 0),
		.monitor_uart_rx_gpio = GPIO_FROM_PINCTRL(CONSOLE_NODE, 1),
#else
		.monitor_uart_tx_gpio = GPIO_FROM_MUX(DT_CHILD(CONSOLE_PINCTRL, group1), 0),
		.monitor_uart_rx_gpio = GPIO_FROM_MUX(DT_CHILD(CONSOLE_PINCTRL, group2), 0),
#endif
#if IS_ENABLED(CONFIG_ZF_STORAGE)
		.card_detect_available = true,
		.card_detect_gpio = GPIO_FROM_SPEC(DT_PATH(zephyr_user), sd_detect_gpios),
		.msc_supported = IS_ENABLED(CONFIG_ZF_USB_MSC),
#if defined(CONFIG_SOC_FAMILY_STM32)
#if IS_ENABLED(CONFIG_SPI_SDHC)
		.storage_gpios = {
			GPIO_FROM_PINCTRL(DT_PARENT(DT_ALIAS(zephyrforge_sd)), 0),
			GPIO_FROM_PINCTRL(DT_PARENT(DT_ALIAS(zephyrforge_sd)), 1),
			GPIO_FROM_PINCTRL(DT_PARENT(DT_ALIAS(zephyrforge_sd)), 2),
			GPIO_FROM_SPEC(DT_PARENT(DT_ALIAS(zephyrforge_sd)), cs_gpios),
			ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
		},
#else
		.storage_gpios = {
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 0),
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 1),
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 2),
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 3),
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 4),
			GPIO_FROM_PINCTRL(DT_ALIAS(zephyrforge_sd), 5),
		},
#endif
#else
#if IS_ENABLED(CONFIG_SPI_SDHC)
		.storage_gpios = {
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, clock), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, data), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, data), 1),
			GPIO_FROM_SPEC(DT_PARENT(DT_ALIAS(zephyrforge_sd)), cs_gpios),
			ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
		},
#else
		.storage_gpios = {
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, clock), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, command_data), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, command_data), 1),
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, command_data), 2),
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, command_data), 3),
			GPIO_FROM_MUX(DT_CHILD(SD_PINCTRL, command_data), 4),
		},
#endif
#endif
#else
		.storage_gpios = {ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
				  ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED},
#endif
#if IS_ENABLED(CONFIG_ZF_LED) && DT_NODE_EXISTS(DT_NODELABEL(zephyrforge_led_default))
		.led_available = true,
		.led_gpio = GPIO_FROM_MUX(DT_CHILD(DT_NODELABEL(zephyrforge_led_default), mosi), 0),
#endif
	};
}

static void reboot_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	sys_reboot(SYS_REBOOT_COLD);
}

K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_handler);

int zf_board_schedule_reboot(void)
{
	return k_work_reschedule(&reboot_work, K_MSEC(ZF_REBOOT_DELAY_MS)) < 0 ? -EIO : 0;
}
