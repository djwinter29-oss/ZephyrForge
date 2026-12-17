#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/fff.h>

DECLARE_FAKE_VOID_FUNC(zf_wifi_settings_complete, int);

void reset_control_fakes(void);
void verify_control_fakes(void);
void expect_board_schedule_reboot(int result);
void expect_led_request(uint8_t colour, int result);
void expect_benchmark_request(bool start, uint32_t size, int result);
void expect_storage_request(int result);
void strict_storage_in_use(void);
void expect_storage_in_use(bool result);
void strict_wifi_test_active(void);
void expect_wifi_test_active(bool result);
void strict_wifi_scan_active(void);
void expect_wifi_scan_active(bool result);
void expect_wifi_test_joined(bool result);
void expect_wifi_test_start(const uint8_t *ssid, uint8_t length, const char *password, int result);
void expect_wifi_test_cancel(void);
void expect_wifi_scan_start(int result);
void expect_wifi_scan_entry(int result);
void scan_output_ssid(const uint8_t *ssid, size_t size);
void scan_output_ssid_length(const uint8_t *length);
void scan_output_rssi(const int8_t *rssi);
void scan_output_security(const uint8_t *security);
