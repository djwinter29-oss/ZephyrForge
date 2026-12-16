#include "fakes.h"

DEFINE_FFF_GLOBALS;
DEFINE_FAKE_VALUE_FUNC(int, zf_board_schedule_reboot);

#if IS_ENABLED(CONFIG_ZF_WIFI)
DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_test_active);
DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_test_joined);
DEFINE_FAKE_VALUE_FUNC(bool, zf_wifi_scan_active);
DEFINE_FAKE_VALUE_FUNC(int, zf_wifi_test_start, const uint8_t *, uint8_t, const char *);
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
