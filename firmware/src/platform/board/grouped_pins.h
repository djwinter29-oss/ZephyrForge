#ifndef ZEPHYRFORGE_GROUPED_PINS_H
#define ZEPHYRFORGE_GROUPED_PINS_H

#include "platform/board/board_pins.h"

#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#define CONSOLE_NODE DT_CHOSEN(zephyr_console)
#define CONSOLE_PINCTRL DT_PHANDLE_BY_IDX(CONSOLE_NODE, pinctrl_0, 0)
#define SD_NODE DT_ALIAS(zephyrforge_sd)
#define SD_PINCTRL DT_PHANDLE_BY_IDX(SD_NODE, pinctrl_0, 0)
#define SD_SPI_PINCTRL DT_PHANDLE_BY_IDX(DT_PARENT(SD_NODE), pinctrl_0, 0)
#define GPIO_FROM_MUX(node, index) (((DT_PROP_BY_IDX(node, pinmux, index)) >> shift) & mask)

/** Pico and Espressif use the same named pin groups with different pinmux encodings. */
static inline void zf_grouped_pin_snapshot(zf_config_t *out, uint32_t shift, uint32_t mask)
{
	*out = (zf_config_t){
#if DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(uart0))
		.monitor_uart_index = 0u,
#elif DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(uart1))
		.monitor_uart_index = 1u,
#else
		.monitor_uart_index = ZF_GPIO_UNASSIGNED,
#endif
		.monitor_uart_tx_gpio = GPIO_FROM_MUX(DT_CHILD(CONSOLE_PINCTRL, group1), 0),
		.monitor_uart_rx_gpio = GPIO_FROM_MUX(DT_CHILD(CONSOLE_PINCTRL, group2), 0),
#if IS_ENABLED(CONFIG_ZF_STORAGE)
		.card_detect_available = true,
		.card_detect_gpio = DT_GPIO_PIN(DT_PATH(zephyr_user), sd_detect_gpios),
#if IS_ENABLED(CONFIG_SPI_SDHC)
		.storage_gpios = {
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, clock), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, data), 0),
			GPIO_FROM_MUX(DT_CHILD(SD_SPI_PINCTRL, data), 1),
			DT_GPIO_PIN(DT_PARENT(SD_NODE), cs_gpios),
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
#else
		.storage_gpios = {ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
				  ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED},
#endif
#if IS_ENABLED(CONFIG_ZF_LED_RGB) && DT_NODE_EXISTS(DT_NODELABEL(zephyrforge_led_default))
		.led_available = true,
		.led_gpio = GPIO_FROM_MUX(DT_CHILD(DT_NODELABEL(zephyrforge_led_default), mosi), 0),
		.led_rgb = true,
#elif IS_ENABLED(CONFIG_ZF_LED_GPIO) && DT_NODE_EXISTS(DT_ALIAS(led0))
		.led_available = true,
		.led_gpio = DT_GPIO_PIN(DT_ALIAS(led0), gpios),
#endif
	};
}

#endif
