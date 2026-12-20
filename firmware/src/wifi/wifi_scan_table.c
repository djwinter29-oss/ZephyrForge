#include "wifi/wifi_scan_table.h"

#include <errno.h>
#include <string.h>

/** Scan results for the current scan generation. */
static struct {
	zf_wifi_scan_entry_t entries[ZF_WIFI_SCAN_TABLE_MAX]; /**< Valid scan results. */
	uint8_t count; /**< Valid entry count. */
} table;

void zf_wifi_scan_table_reset(void)
{
	memset(&table, 0, sizeof(table));
}

uint8_t zf_wifi_scan_table_count(void)
{
	return table.count;
}

int zf_wifi_scan_table_get(uint8_t index, zf_wifi_scan_entry_t *out)
{
	if (out == NULL || index >= table.count) {
		return -EINVAL;
	}
	*out = table.entries[index];
	return 0;
}

int zf_wifi_scan_table_add(const uint8_t *ssid, uint8_t ssid_length, int rssi, uint8_t security)
{
	zf_wifi_scan_entry_t entry = {0};
	uint8_t index;

	if (ssid_length > ZF_SSID_MAX_BYTES || (ssid_length != 0 && ssid == NULL)) {
		return -EINVAL;
	}
	if (ssid_length == 0) {
		return 0;
	}
	entry.rssi = (int8_t)(rssi < INT8_MIN ? INT8_MIN : rssi > INT8_MAX ? INT8_MAX : rssi);
	for (index = 0; index < table.count; ++index) {
		if (table.entries[index].ssid_length == ssid_length &&
		    memcmp(table.entries[index].ssid, ssid, ssid_length) == 0) {
			if (entry.rssi <= table.entries[index].rssi) {
				return 0;
			}
			break;
		}
	}
	if (index == table.count && table.count == ZF_WIFI_SCAN_TABLE_MAX) {
		if (entry.rssi <= table.entries[table.count - 1].rssi) {
			return 0;
		}
		index = table.count - 1;
		while (index > 0 && table.entries[index - 1].rssi == table.entries[index].rssi) {
			--index;
		}
	} else if (index == table.count) {
		++table.count;
	}
	memcpy(entry.ssid, ssid, ssid_length);
	entry.ssid_length = ssid_length;
	entry.security = security;
	while (index > 0 && table.entries[index - 1].rssi < entry.rssi) {
		table.entries[index] = table.entries[index - 1];
		--index;
	}
	table.entries[index] = entry;
	return 0;
}
