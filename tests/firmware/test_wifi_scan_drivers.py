"""Exercise Wi-Fi driver boundaries with controlled radio results."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ZEPHYR_BASE = os.environ.get("ZEPHYR_BASE")


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 2]


def run_c(source):
    with tempfile.TemporaryDirectory(prefix="zf-wifi-scan-") as directory:
        executable = Path(directory) / "scan-test"
        subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-",
                        "-o", str(executable)], input=source, text=True, check=True)
        subprocess.run([str(executable)], check=True)


class WifiRadioTests(unittest.TestCase):
    def test_airoc_requires_explicit_radio_disassociation(self):
        source = (Path(__file__).resolve().parents[2] / "firmware/src/wifi/wifi_driver.c").read_text()
        stubs = r"""
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#define CONFIG_DT_HAS_INFINEON_AIROC_WIFI_ENABLED 1
#define WIFI_MAC_ADDR_LEN 6
enum { WHD_SUCCESS, WHD_WLAN_NOTASSOCIATED, WHD_ERROR, WLC_GET_BSSID };
typedef int whd_result_t;
typedef void *whd_interface_t;
static int response;
static whd_interface_t airoc_wifi_get_whd_interface(void) { return &response; }
static int whd_wifi_get_ioctl_buffer(void *radio, int command, uint8_t *data, uint16_t size)
{
    assert(radio == &response && command == WLC_GET_BSSID && data && size == 6);
    return response;
}
"""
        checks = r"""
int main(void)
{
    response = WHD_SUCCESS;
    assert(confirm_down() == -EBUSY);
    response = WHD_ERROR;
    assert(confirm_down() == -EIO);
    response = WHD_WLAN_NOTASSOCIATED;
    assert(confirm_down() == 0);
}
"""
        run_c(stubs + function(source, "static int confirm_down(") + checks)


@unittest.skipUnless(ZEPHYR_BASE, "requires patched Zephyr source in ZEPHYR_BASE")
class WifiScanDriverTests(unittest.TestCase):
    def test_airoc_preserves_binary_ssid_and_reports_abort(self):
        source = (Path(ZEPHYR_BASE) / "drivers/wifi/infineon/airoc_wifi.c").read_text()
        stubs = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
typedef struct {
    struct { unsigned int length; char value[32]; } SSID;
    int channel, band, security, signal_strength;
    uint8_t BSSID[6];
} whd_scan_result_t;
typedef enum { WHD_SCAN_INCOMPLETE, WHD_SCAN_COMPLETED_SUCCESSFULLY, WHD_SCAN_ABORTED } whd_scan_status_t;
struct wifi_scan_result {
    char ssid[33];
    unsigned int ssid_length, channel, band, security;
    int8_t rssi;
    unsigned int mac_length;
    uint8_t mac[6];
};
struct airoc_wifi_data {
    void *iface;
    void (*scan_rslt_cb)(void *, int, struct wifi_scan_result *);
};
static int convert_whd_band_to_zephyr(int value) { return value; }
static int convert_whd_security_to_zephyr(int value) { return value; }
"""
        checks = r"""
static struct wifi_scan_result received;
static int completion;
static void capture(void *iface, int status, struct wifi_scan_result *entry)
{
    (void)iface;
    if (entry) received = *entry;
    else completion = status;
}
int main(void)
{
    whd_scan_result_t input = {.SSID = {.length = 3, .value = {'a', 0, 'b'}}};
    whd_scan_result_t *ptr = &input;
    struct airoc_wifi_data data = {.scan_rslt_cb = capture};
    scan_callback(&ptr, &data, WHD_SCAN_INCOMPLETE);
    assert(received.ssid_length == 3 && memcmp(received.ssid, "a\0b", 3) == 0);
    scan_callback(NULL, &data, WHD_SCAN_ABORTED);
    assert(completion == -ECANCELED && data.scan_rslt_cb == NULL);
    data.scan_rslt_cb = capture;
    scan_callback(NULL, &data, WHD_SCAN_COMPLETED_SUCCESSFULLY);
    assert(completion == 0 && data.scan_rslt_cb == NULL);
    return 0;
}
"""
        run_c(stubs + function(source, "static void parse_scan_result(")
              + function(source, "static void scan_callback(") + checks)

    def test_esp32_reports_scan_fetch_failure(self):
        source = (Path(ZEPHYR_BASE) / "drivers/wifi/esp32/src/esp_wifi_drv.c").read_text()
        stubs = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define WIFI_SSID_MAX_LEN 32
#define WIFI_MAC_ADDR_LEN 6
#define LOG_WRN(...) ((void)0)
enum {
    WIFI_AUTH_OPEN, WIFI_AUTH_OWE, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA3_PSK,
    WIFI_AUTH_WPA_WPA2_PSK, WIFI_AUTH_WPA2_WPA3_PSK, WIFI_AUTH_DPP, WIFI_AUTH_WAPI_PSK,
    WIFI_AUTH_WPA_ENTERPRISE, WIFI_AUTH_WPA2_ENTERPRISE, WIFI_AUTH_WPA3_ENTERPRISE,
    WIFI_AUTH_WPA2_WPA3_ENTERPRISE, WIFI_AUTH_WPA3_ENT_192, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK
};
enum {
    WIFI_SECURITY_TYPE_NONE, WIFI_SECURITY_TYPE_OWE, WIFI_SECURITY_TYPE_PSK, WIFI_SECURITY_TYPE_SAE,
    WIFI_SECURITY_TYPE_WPA_AUTO_PERSONAL, WIFI_SECURITY_TYPE_DPP, WIFI_SECURITY_TYPE_WAPI,
    WIFI_SECURITY_TYPE_EAP, WIFI_SECURITY_TYPE_WEP, WIFI_SECURITY_TYPE_WPA_PSK, WIFI_SECURITY_TYPE_UNKNOWN
};
enum { WIFI_WPA3_ENTERPRISE_ONLY, WIFI_WPA3_ENTERPRISE_NA, WIFI_WPA3_ENTERPRISE_SUITEB_192 };
typedef int esp_err_t;
typedef struct { int status; } wifi_event_sta_scan_done_t;
typedef struct {
    char ssid[33];
    int rssi, primary, authmode;
    uint8_t bssid[6];
} wifi_ap_record_t;
struct wifi_scan_result {
    char ssid[33];
    int ssid_length, rssi, channel, band, mac_length, security, wpa3_ent_type;
    uint8_t mac[6];
};
static struct {
    void *scan_iface;
    void (*scan_cb)(void *, int, struct wifi_scan_result *);
} esp32_data;
static int fetch_status, fetch_count, result_count, completion;
static esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *record)
{
    if (fetch_count++ == 0) {
        *record = (wifi_ap_record_t){.ssid = "test", .authmode = WIFI_AUTH_OPEN};
        return ESP_OK;
    }
    return fetch_status;
}
static int wifi_utils_chan_to_band(int channel) { return channel; }
static void esp_wifi_clear_ap_list(void) {}
static void k_yield(void) {}
static void capture(void *iface, int status, struct wifi_scan_result *entry)
{
    (void)iface;
    if (entry) ++result_count;
    else completion = status;
}
"""
        checks = r"""
int main(void)
{
    wifi_event_sta_scan_done_t event = {0};
    esp32_data.scan_cb = capture;
    fetch_status = ESP_FAIL;
    scan_done_handler(&event);
    assert(result_count == 1 && completion == 0 && esp32_data.scan_cb == NULL);
    esp32_data.scan_cb = capture;
    fetch_count = result_count = 0;
    fetch_status = -42;
    scan_done_handler(&event);
    assert(result_count == 1 && completion == -EIO && esp32_data.scan_cb == NULL);
    esp32_data.scan_cb = capture;
    fetch_count = 0;
    fetch_status = ESP_FAIL;
    event.status = 1;
    scan_done_handler(&event);
    assert(completion == -EIO);
    return 0;
}
"""
        run_c(stubs + function(source, "static void scan_done_handler(") + checks)


if __name__ == "__main__":
    unittest.main()
