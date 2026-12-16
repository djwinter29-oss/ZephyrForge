#include <zephyr/fff.h>
#include "platform/board.h"
#include "wifi/wifi.h"

DECLARE_FAKE_VALUE_FUNC(int, zf_board_schedule_reboot);

#if IS_ENABLED(CONFIG_ZF_WIFI)
DECLARE_FAKE_VALUE_FUNC(bool, zf_wifi_test_active);
DECLARE_FAKE_VALUE_FUNC(bool, zf_wifi_test_joined);
DECLARE_FAKE_VALUE_FUNC(bool, zf_wifi_scan_active);
DECLARE_FAKE_VALUE_FUNC(int, zf_wifi_test_start, const uint8_t *, uint8_t, const char *);
DECLARE_FAKE_VOID_FUNC(zf_wifi_test_cancel);
DECLARE_FAKE_VALUE_FUNC(int, zf_wifi_scan_start);
DECLARE_FAKE_VALUE_FUNC(int, zf_wifi_scan_entry, uint16_t, uint8_t, uint8_t *, uint8_t *, int8_t *, uint8_t *);
#endif

void reset_board_fakes(void);
