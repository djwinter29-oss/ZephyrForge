#include "platform/soc/stm32/pins.h"

#include <zephyr/devicetree.h>
#include <zephyr/dt-bindings/pinctrl/stm32-pinctrl.h>
#include <zephyr/sys/util.h>

/* Report pins as 16 lines per GPIO port, starting at PA0. */
#define PIN_FROM_MUX(mux) ((((mux) >> STM32_PORT_SHIFT) & STM32_PORT_MASK) * 16u + \
			   (((mux) >> STM32_LINE_SHIFT) & STM32_LINE_MASK))
#define GPIO_FROM_PINCTRL(node, index) PIN_FROM_MUX(DT_PROP(DT_PHANDLE_BY_IDX(node, pinctrl_0, index), pinmux))
#define GPIO_FROM_SPEC(node, prop) \
	(((DT_REG_ADDR(DT_GPIO_CTLR(node, prop)) - DT_REG_ADDR(DT_NODELABEL(gpioa))) / 0x400u) * 16u + \
	 DT_GPIO_PIN(node, prop))

#define CONSOLE_NODE DT_CHOSEN(zephyr_console)
#define SD_NODE DT_ALIAS(zephyrforge_sd)
#define SPI_NODE DT_PARENT(SD_NODE)

void zf_stm32_pin_snapshot(zf_config_t *out)
{
	*out = (zf_config_t){
#if DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(usart2))
		.monitor_uart_index = 2u,
#elif DT_SAME_NODE(CONSOLE_NODE, DT_NODELABEL(usart3))
		.monitor_uart_index = 3u,
#else
		.monitor_uart_index = ZF_GPIO_UNASSIGNED,
#endif
		.monitor_uart_tx_gpio = GPIO_FROM_PINCTRL(CONSOLE_NODE, 0),
		.monitor_uart_rx_gpio = GPIO_FROM_PINCTRL(CONSOLE_NODE, 1),
#if IS_ENABLED(CONFIG_ZF_STORAGE)
		.card_detect_available = true,
		.card_detect_gpio = GPIO_FROM_SPEC(DT_PATH(zephyr_user), sd_detect_gpios),
#if IS_ENABLED(CONFIG_SPI_SDHC)
		.storage_gpios = {
			GPIO_FROM_PINCTRL(SPI_NODE, 0), GPIO_FROM_PINCTRL(SPI_NODE, 1),
			GPIO_FROM_PINCTRL(SPI_NODE, 2), GPIO_FROM_SPEC(SPI_NODE, cs_gpios),
			ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
		},
#else
		.storage_gpios = {
			GPIO_FROM_PINCTRL(SD_NODE, 0), GPIO_FROM_PINCTRL(SD_NODE, 1),
			GPIO_FROM_PINCTRL(SD_NODE, 2), GPIO_FROM_PINCTRL(SD_NODE, 3),
			GPIO_FROM_PINCTRL(SD_NODE, 4), GPIO_FROM_PINCTRL(SD_NODE, 5),
		},
#endif
#else
		.storage_gpios = {ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED,
				  ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED, ZF_GPIO_UNASSIGNED},
#endif
#if IS_ENABLED(CONFIG_ZF_LED_GPIO) && DT_NODE_EXISTS(DT_ALIAS(led0))
		.led_available = true,
		.led_gpio = GPIO_FROM_SPEC(DT_ALIAS(led0), gpios),
#endif
	};
}
