#include "led/backend.h"

#include <airoc_wifi.h>
#include <whd_types_int.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <errno.h>

#define LED_NODE DT_PATH(zephyr_user)
#if !DT_NODE_HAS_PROP(LED_NODE, led_gpios)
#error "Pico W LED requires boards/rpi_pico/pico-w.overlay"
#endif
#define LED_CONTROLLER DT_GPIO_CTLR(LED_NODE, led_gpios)
#define LED_PIN DT_GPIO_PIN(LED_NODE, led_gpios)

BUILD_ASSERT(DT_NODE_HAS_COMPAT(LED_CONTROLLER, infineon_cyw43_gpio), "Pico W LED needs CYW43 GPIO");
BUILD_ASSERT(LED_PIN < 3, "Invalid CYW43 LED GPIO");

static const struct device *const radio = DEVICE_DT_GET(DT_PARENT(LED_CONTROLLER));

int zf_led_backend_write(uint8_t value)
{
	whd_interface_t interface = airoc_wifi_get_whd_interface();
	const uint32_t mask = BIT(LED_PIN);
	const bool active_low = (DT_GPIO_FLAGS(LED_NODE, led_gpios) & GPIO_ACTIVE_LOW) != 0;
	uint32_t command[] = {sys_cpu_to_le32(mask), sys_cpu_to_le32((!!value != active_low) ? mask : 0)};

	if (!device_is_ready(radio) || interface == NULL) {
		return -ENODEV;
	}
	/* CYW43 gpioout needs both a mask and value to leave the other radio GPIOs unchanged. */
	return whd_wifi_set_iovar_buffer(interface, "gpioout", command, sizeof(command)) == WHD_SUCCESS ? 0 : -EIO;
}

int zf_led_backend_init(void)
{
	return zf_led_backend_write(0);
}

bool zf_led_backend_valid(uint8_t value)
{
	return value <= 1;
}
