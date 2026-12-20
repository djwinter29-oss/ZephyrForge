#include "board_fakes.h"

#include <errno.h>
#include <string.h>

#include "settings/settings.h"

DEFINE_FFF_GLOBALS;
DEFINE_FAKE_VALUE_FUNC(int, zf_board_schedule_reboot);

#if IS_ENABLED(CONFIG_ZF_WIFI)
int zf_wifi_set_ssid(const uint8_t *ssid, uint8_t length, bool *changed)
{
	uint8_t current[ZF_SSID_MAX_BYTES];
	uint8_t current_length;
	int err;

	if (length > ZF_SSID_MAX_BYTES || (!ssid && length)) {
		return -EINVAL;
	}
	err = zf_settings_read_wifi(current, &current_length, NULL, NULL);
	if (err) {
		return err;
	}
	*changed = length != current_length || (length && memcmp(ssid, current, length) != 0);
	return *changed ? zf_settings_write_wifi(ssid, length, NULL, 0) : 0;
}

int zf_wifi_set_password(const uint8_t *password, uint8_t length)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	uint8_t ssid_length;
	int err = zf_settings_read_wifi(ssid, &ssid_length, NULL, NULL);

	if (err) {
		return err;
	}
	return length && !ssid_length ? -ENOENT : zf_settings_write_wifi(ssid, ssid_length, password, length);
}

uint16_t zf_wifi_settings_begin(void)
{
	return 1;
}

void zf_wifi_settings_complete(uint16_t generation, int result)
{
	ARG_UNUSED(generation);
	(void)result;
}

DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_test_active);
DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_test_joined);
DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_scan_active);
DEFINE_FAKE_VALUE_FUNC(int, zf_wifi_test_start);
DEFINE_FAKE_VOID_FUNC(zf_wifi_test_cancel);
DEFINE_FAKE_VALUE_FUNC(int, zf_wifi_scan_start);
DEFINE_FAKE_VALUE_FUNC(int, zf_wifi_scan_entry, uint16_t, uint8_t, uint8_t *, uint8_t *, int8_t *, uint8_t *);
#endif

void reset_board_fakes(void)
{
	RESET_FAKE(zf_board_schedule_reboot);
#if IS_ENABLED(CONFIG_ZF_WIFI)
	RESET_FAKE(zf_wifi_test_active);
	RESET_FAKE(zf_wifi_test_joined);
	RESET_FAKE(zf_wifi_scan_active);
	RESET_FAKE(zf_wifi_test_start);
	RESET_FAKE(zf_wifi_test_cancel);
	RESET_FAKE(zf_wifi_scan_start);
	RESET_FAKE(zf_wifi_scan_entry);
#endif
	FFF_RESET_HISTORY();
}
