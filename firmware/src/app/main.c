#include "platform/board/board.h"
#include "app/capabilities.h"
#include "led/led.h"
#include "management/control.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "management/telemetry.h"
#include "usb/usb_device.h"
#include "bluetooth/ble_gatt.h"
#include "shell/ssh_shell.h"
#include "wifi/wifi.h"
#include "app/version.h"
#include "app/runtime.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

int main(void)
{
	uint8_t ssid_length;
	uint8_t key_length;
	bool wifi_enabled;
	bool ble_enabled;
	int64_t settings_started;
	int err;

	zf_board_init();
	settings_started = k_uptime_get();
	err = zf_settings_load();
	int status_err = zf_settings_read_wifi(NULL, &ssid_length, NULL, NULL);

	if (!status_err) {
		status_err = zf_settings_read_ble_key(NULL, &key_length);
	}

	if (status_err) {
		printk("Boot settings unavailable (%d)\n", status_err);
		return status_err;
	}
	zf_app_lock();
	zf_control_init();
	wifi_enabled = ssid_length != 0 && (ZF_RADIO_MASK & ZF_WIRELESS_WIFI);
	ble_enabled = key_length != 0 && (ZF_RADIO_MASK & ZF_WIRELESS_BLE);
	zf_app_unlock();
	printk("ZephyrForge %s (%s)\n", ZEPHYRFORGE_VERSION, zf_board_serial());
	printk("Boot settings load: %lld ms\n", (long long)(k_uptime_get() - settings_started));
	if (err) {
		printk("Boot settings load failed (%d); defaults are active\n", err);
	}

	zf_telemetry_init();
	/*
	 * Optional service startup is recoverable in place: storage/Wi-Fi/BLE retain their own failure state and
	 * retries, while USB and SSH failures leave the remaining available management/diagnostic paths running.
	 */
	zf_led_init();
	zf_storage_init();
	zf_wifi_init(wifi_enabled);
	zf_ble_gatt_init(ble_enabled);
	if (zf_usb_device_init() != 0) {
		printk("USB HID unavailable\n");
	}
	zf_storage_start();
	zf_ssh_shell_init();

	while (true) {
		zf_app_lock();
		zf_control_tick(k_uptime_get());
		zf_app_unlock();
		zf_telemetry_set_active(zf_usb_device_configured() || zf_ble_gatt_state() == ZF_BLE_CONNECTED);
		zf_wifi_poll();
		zf_telemetry_poll();
		zf_usb_device_poll();
		int64_t now = k_uptime_get();
		const int64_t deadlines[] = {
			zf_telemetry_next_deadline(),
			zf_wifi_next_deadline(),
			zf_usb_device_next_deadline(),
		};
		int64_t deadline = INT64_MAX;

		for (size_t i = 0; i < ARRAY_SIZE(deadlines); ++i) {
			if (deadlines[i] < deadline) {
				deadline = deadlines[i];
			}
		}
		zf_app_wait(deadline == INT64_MAX ? INT64_MAX : MAX(0, deadline - now));
	}
	return 0;
}
