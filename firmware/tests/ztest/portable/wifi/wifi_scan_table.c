#include <zephyr/ztest.h>
#include "wifi/wifi_scan_table.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static void before(void *fixture)
{
	(void)fixture;
	zf_wifi_scan_table_reset();
}

static void add(const char *ssid, int rssi)
{
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)ssid, (uint8_t)strlen(ssid), rssi, 0x05u));
}

static zf_wifi_scan_entry_t entry_at(uint8_t index)
{
	zf_wifi_scan_entry_t entry;

	zassert_ok(zf_wifi_scan_table_get(index, &entry));
	return entry;
}

ZTEST(wifi_scan_table, test_duplicates_keep_strongest_and_empty_ssid_is_ignored)
{
	add("", -10);
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"home", 4, -70, 1));
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"home", 4, -80, 2));
	zassert_equal(1, entry_at(0).security);
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"home", 4, -40, 4));
	zassert_equal(1, zf_wifi_scan_table_count());
	zassert_equal(-40, entry_at(0).rssi);
	zassert_equal(4, entry_at(0).security);
}

ZTEST(wifi_scan_table, test_full_table_evicts_weakest_only_for_stronger_result)
{
	char ssid[4];

	for (uint8_t i = 0; i < ZF_WIFI_SCAN_TABLE_MAX; ++i) {
		snprintf(ssid, sizeof(ssid), "n%u", i);
		add(ssid, -50 - i);
	}
	add("weak", -90);
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, zf_wifi_scan_table_count());
	for (uint8_t i = 0; i < zf_wifi_scan_table_count(); ++i) {
		zassert_not_equal(0, memcmp(entry_at(i).ssid, "weak", 4));
	}
	add("strong", -20);
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, zf_wifi_scan_table_count());
	zassert_mem_equal("strong", entry_at(0).ssid, 6);
	zassert_mem_equal("n16", entry_at(ZF_WIFI_SCAN_TABLE_MAX - 1).ssid, 3);
}

ZTEST(wifi_scan_table, test_full_table_uses_clamped_rssi_for_eviction)
{
	char ssid[4];

	for (uint8_t i = 0; i < ZF_WIFI_SCAN_TABLE_MAX; ++i) {
		snprintf(ssid, sizeof(ssid), "p%u", i);
		zassert_ok(zf_wifi_scan_table_add((const uint8_t *)ssid, (uint8_t)strlen(ssid), 200 + i, 1));
	}
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"tie", 3, 300, 2));
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, zf_wifi_scan_table_count());
	for (uint8_t i = 0; i < zf_wifi_scan_table_count(); ++i) {
		zassert_not_equal(0, memcmp(entry_at(i).ssid, "tie", 3));
	}
}

ZTEST(wifi_scan_table, test_overlong_ssid_is_rejected_and_rssi_clamped)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES + 4];

	memset(ssid, 'a', sizeof(ssid));
	zassert_equal(-EINVAL, zf_wifi_scan_table_add(ssid, sizeof(ssid), -300, 0));
	zassert_equal(0, zf_wifi_scan_table_count());
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"low", 3, -300, 0));
	zassert_equal(INT8_MIN, entry_at(0).rssi);
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"high", 4, 300, 1));
	zassert_equal(INT8_MAX, entry_at(0).rssi);
	zassert_ok(zf_wifi_scan_table_add((const uint8_t *)"high", 4, 400, 2));
	zassert_equal(1, entry_at(0).security, "equal clamped RSSI keeps the first result");
}

ZTEST(wifi_scan_table, test_maximum_length_ssid_needs_no_terminator)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];

	memset(ssid, 'x', sizeof(ssid));
	zassert_ok(zf_wifi_scan_table_add(ssid, sizeof(ssid), -50, 1));
	zassert_equal(1, zf_wifi_scan_table_count());
	zassert_equal(sizeof(ssid), entry_at(0).ssid_length);
	zassert_mem_equal(ssid, entry_at(0).ssid, sizeof(ssid));

	zassert_ok(zf_wifi_scan_table_add(ssid, sizeof(ssid) - 1, -60, 2));
	zassert_equal(2, zf_wifi_scan_table_count());
	zassert_equal(sizeof(ssid) - 1, entry_at(1).ssid_length);
	zassert_mem_equal(ssid, entry_at(1).ssid, sizeof(ssid) - 1);
}

ZTEST(wifi_scan_table, test_invalid_inputs_are_rejected)
{
	add("saved", -50);
	zassert_equal(-EINVAL, zf_wifi_scan_table_add(NULL, 1, -40, 0));
	zassert_equal(0, zf_wifi_scan_table_add(NULL, 0, -40, 0));
	zassert_equal(1, zf_wifi_scan_table_count());
	zassert_mem_equal("saved", entry_at(0).ssid, 5);
}

ZTEST(wifi_scan_table, test_ssids_are_compared_as_raw_bytes)
{
	const uint8_t first[] = {'a', 0, 'b'};
	const uint8_t other[] = {'a', 0, 'c'};

	zassert_ok(zf_wifi_scan_table_add(first, sizeof(first), -50, 1));
	zassert_ok(zf_wifi_scan_table_add(other, sizeof(other), -40, 2));
	zassert_ok(zf_wifi_scan_table_add(first, sizeof(first), -30, 3));
	zassert_equal(2, zf_wifi_scan_table_count());
	zassert_mem_equal(first, entry_at(0).ssid, sizeof(first));
	zassert_equal(-30, entry_at(0).rssi);
	zassert_equal(3, entry_at(0).security);
	zassert_mem_equal(other, entry_at(1).ssid, sizeof(other));
}

ZTEST(wifi_scan_table, test_add_keeps_entries_ordered)
{
	add("a", -60);
	add("b", -30);
	zassert_equal('b', entry_at(0).ssid[0]);
	zassert_equal('a', entry_at(1).ssid[0]);
	add("c", -60);
	zassert_equal('b', entry_at(0).ssid[0]);
	zassert_equal('a', entry_at(1).ssid[0]);
	zassert_equal('c', entry_at(2).ssid[0]);
	add("d", -45);
	zassert_equal('b', entry_at(0).ssid[0]);
	zassert_equal('d', entry_at(1).ssid[0]);
	zassert_equal('a', entry_at(2).ssid[0]);
	zassert_equal('c', entry_at(3).ssid[0]);
}

ZTEST(wifi_scan_table, test_stronger_duplicate_moves_after_existing_equal_strength)
{
	add("a", -80);
	add("b", -40);
	add("c", -60);
	add("a", -40);
	zassert_equal(3, zf_wifi_scan_table_count());
	zassert_equal('b', entry_at(0).ssid[0]);
	zassert_equal('a', entry_at(1).ssid[0]);
	zassert_equal('c', entry_at(2).ssid[0]);
	zassert_equal(-40, entry_at(1).rssi);
}

ZTEST(wifi_scan_table, test_full_table_evicts_first_weakest_tie)
{
	char ssid[4];

	for (uint8_t i = 0; i < ZF_WIFI_SCAN_TABLE_MAX; ++i) {
		snprintf(ssid, sizeof(ssid), "n%u", i);
		add(ssid, i < ZF_WIFI_SCAN_TABLE_MAX - 2 ? -40 : -80);
	}
	add("new", -60);
	zassert_equal(ZF_WIFI_SCAN_TABLE_MAX, zf_wifi_scan_table_count());
	zassert_mem_equal("new", entry_at(ZF_WIFI_SCAN_TABLE_MAX - 2).ssid, 3);
	zassert_mem_equal("n17", entry_at(ZF_WIFI_SCAN_TABLE_MAX - 1).ssid, 3);
}

ZTEST(wifi_scan_table, test_get_copies_entry_before_later_mutation)
{
	zf_wifi_scan_entry_t copied;

	add("kept", -50);
	zassert_ok(zf_wifi_scan_table_get(0, &copied));
	zf_wifi_scan_table_reset();
	add("new", -20);
	zassert_mem_equal("kept", copied.ssid, 4);
	zassert_equal(-50, copied.rssi);
	zassert_equal(-EINVAL, zf_wifi_scan_table_get(1, &copied));
	zassert_equal(-EINVAL, zf_wifi_scan_table_get(0, NULL));
}

ZTEST_SUITE(wifi_scan_table, NULL, NULL, before, NULL, NULL);
