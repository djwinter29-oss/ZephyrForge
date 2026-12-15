#include <zephyr/ztest.h>
#include "wifi/wifi_scan_table.h"

#include <stdio.h>
#include <string.h>

static zf_wifi_scan_table_t table;

static void before(void *fixture)
{
	(void)fixture;
	memset(&table, 0, sizeof(table));
}

static void add(const char *ssid, int rssi)
{
	zf_wifi_scan_table_add(&table, (const uint8_t *)ssid, (uint8_t)strlen(ssid), rssi, 0x05u);
}

ZTEST(wifi_scan_table, test_duplicates_keep_strongest_and_empty_ssid_is_ignored)
{
	add("", -10);
	zf_wifi_scan_table_add(&table, (const uint8_t *)"home", 4, -70, 1);
	zf_wifi_scan_table_add(&table, (const uint8_t *)"home", 4, -80, 2);
	zassert_equal(1, table.entries[0].security);
	zf_wifi_scan_table_add(&table, (const uint8_t *)"home", 4, -40, 4);
	zassert_equal(1, table.count);
	zassert_equal(-40, table.entries[0].rssi);
	zassert_equal(4, table.entries[0].security);
}

ZTEST(wifi_scan_table, test_full_table_evicts_weakest_only_for_stronger_result)
{
	char ssid[4];

	for (uint8_t i = 0; i < ZF_WIFI_SCAN_TABLE_MAX; ++i) {
		snprintf(ssid, sizeof(ssid), "n%u", i);
		add(ssid, -50 - i);
	}
	add("weak", -90);
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, table.count);
	for (uint8_t i = 0; i < table.count; ++i) {
		zassert_not_equal(0, memcmp(table.entries[i].ssid, "weak", 4));
	}
	add("strong", -20);
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, table.count);
	zassert_mem_equal("strong", table.entries[ZF_WIFI_SCAN_TABLE_MAX - 1].ssid, 6);
}

ZTEST(wifi_scan_table, test_long_ssid_is_truncated_and_rssi_clamped)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES + 4];

	memset(ssid, 'a', sizeof(ssid));
	zf_wifi_scan_table_add(&table, ssid, sizeof(ssid), -300, 0);
	zassert_equal(ZF_SSID_MAX_BYTES, table.entries[0].ssid_length);
	zassert_equal(INT8_MIN, table.entries[0].rssi);
	zf_wifi_scan_table_add(&table, (const uint8_t *)"b", 1, 300, 0);
	zassert_equal(INT8_MAX, table.entries[1].rssi);
}

ZTEST(wifi_scan_table, test_sort_is_descending_and_stable)
{
	add("a", -60);
	add("b", -30);
	add("c", -60);
	zf_wifi_scan_table_sort(&table);
	zassert_equal('b', table.entries[0].ssid[0]);
	zassert_equal('a', table.entries[1].ssid[0]);
	zassert_equal('c', table.entries[2].ssid[0]);
}

ZTEST_SUITE(wifi_scan_table, NULL, NULL, before, NULL, NULL);
