#include "bluetooth/ble_gatt.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

extern const struct bt_gatt_attr attr_device_information[];
void zf_ble_test_connected(struct bt_conn *conn, uint8_t err);
void zf_ble_test_disconnected(struct bt_conn *conn, uint8_t reason);
void zf_ble_test_recycled(void);
void zf_ble_test_slow_down(void);
void zf_ble_test_reset_state(void);

static int enable_result;
static int adv_result;
static unsigned int enable_calls;
static unsigned int adv_calls;
static unsigned int stop_calls;
static unsigned int cancel_calls;
static unsigned int wakeups;
static unsigned int schedules;
static int reschedule_result;
static int cancel_result;
static uint16_t interval;
static char name[32];
static const char *serial;

int zf_ble_test_bt_enable(void) { ++enable_calls; return enable_result; }
int zf_ble_test_bt_set_name(const char *value) { snprintf(name, sizeof(name), "%s", value); return 0; }
int zf_ble_test_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad, size_t ad_len,
			  const struct bt_data *sd, size_t sd_len)
{
	zassert_equal(ad_len, 1);
	zassert_equal(ad[0].type, BT_DATA_FLAGS);
	zassert_equal(sd_len, 1);
	zassert_equal(sd[0].type, BT_DATA_NAME_COMPLETE);
	zassert_equal(sd[0].data_len, strlen(name));
	zassert_mem_equal(sd[0].data, name, strlen(name));
	interval = param->interval_min;
	++adv_calls;
	return adv_result;
}
int zf_ble_test_adv_stop(void) { ++stop_calls; return 0; }
struct bt_conn *zf_ble_test_conn_ref(struct bt_conn *conn) { return conn; }
void zf_ble_test_conn_unref(struct bt_conn *conn) { ARG_UNUSED(conn); }
int zf_ble_test_work_reschedule(struct k_work_delayable *work, k_timeout_t delay)
{
	ARG_UNUSED(work);
	ARG_UNUSED(delay);
	++schedules;
	return reschedule_result;
}
int zf_ble_test_work_cancel(struct k_work_delayable *work, struct k_work_sync *sync)
{
	ARG_UNUSED(work);
	ARG_UNUSED(sync);
	++cancel_calls;
	return cancel_result;
}
const char *zf_board_serial(void) { return serial; }
void zf_app_lock(void) {}
void zf_app_unlock(void) {}
void zf_app_wakeup(void) { ++wakeups; }

static void reset(void *fixture)
{
	ARG_UNUSED(fixture);
	zf_ble_test_reset_state();
	enable_result = adv_result = 0;
	reschedule_result = cancel_result = 0;
	enable_calls = adv_calls = stop_calls = cancel_calls = wakeups = schedules = 0;
	interval = 0;
	serial = "50787D173E8C0000";
	memset(name, 0, sizeof(name));
}

ZTEST(ble_gatt, test_public_device_information)
{
	const struct bt_gatt_attr *manufacturer = &attr_device_information[2];
	const struct bt_gatt_attr *model = &attr_device_information[4];
	const struct bt_gatt_attr *revision = &attr_device_information[6];
	char text[32] = {0};

	zassert_equal(bt_uuid_cmp(manufacturer->uuid, BT_UUID_DIS_MANUFACTURER_NAME), 0);
	zassert_equal(bt_uuid_cmp(model->uuid, BT_UUID_DIS_MODEL_NUMBER), 0);
	zassert_equal(bt_uuid_cmp(revision->uuid, BT_UUID_DIS_FIRMWARE_REVISION), 0);
	zassert_equal(manufacturer->perm, BT_GATT_PERM_READ);
	zassert_equal(model->perm, BT_GATT_PERM_READ);
	zassert_equal(revision->perm, BT_GATT_PERM_READ);
	zassert_equal(manufacturer->read(NULL, manufacturer, text, sizeof(text), 0), strlen("Example Devices"));
	zassert_str_equal(text, "Example Devices");
	memset(text, 0, sizeof(text));
	zassert_equal(model->read(NULL, model, text, sizeof(text), 0), strlen("Field Sensor"));
	zassert_str_equal(text, "Field Sensor");
	memset(text, 0, sizeof(text));
	zassert_true(revision->read(NULL, revision, text, sizeof(text), 0) > 0);
	zassert_str_equal(text, "0.0.0");
}

ZTEST(ble_gatt, test_only_standard_services_and_no_pairing)
{
	unsigned int services = 0;

	zassert_false(IS_ENABLED(CONFIG_BT_SMP));
	STRUCT_SECTION_FOREACH(bt_gatt_service_static, service) {
		const struct bt_gatt_attr *primary = &service->attrs[0];
		const struct bt_uuid *uuid = primary->user_data;

		zassert_equal(bt_uuid_cmp(primary->uuid, BT_UUID_GATT_PRIMARY), 0);
		zassert_true(bt_uuid_cmp(uuid, BT_UUID_GAP) == 0 || bt_uuid_cmp(uuid, BT_UUID_GATT) == 0 ||
			     bt_uuid_cmp(uuid, BT_UUID_DIS) == 0, "unexpected GATT service");
		++services;
	}
	zassert_equal(services, 3);
}

ZTEST(ble_gatt, test_advertising_retry_and_connection)
{
	static uint8_t conn_storage;
	struct bt_conn *conn = (struct bt_conn *)&conn_storage;

	zf_ble_gatt_init(false);
	zassert_equal(enable_calls, 0);
	zf_ble_gatt_init(true);
	zassert_equal(enable_calls, 1);
	zassert_str_equal(name, "ZF-73E8C");
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);
	zassert_equal(interval, 96);
	adv_result = -EIO;
	zf_ble_test_slow_down();
	zassert_equal(stop_calls, 1);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(schedules, 2);
	adv_result = 0;
	zf_ble_test_slow_down();
	zassert_equal(interval, 800);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);
	zf_ble_test_connected(conn, 0);
	zassert_equal(cancel_calls, 1);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_CONNECTED);
	zf_ble_test_disconnected(conn, 0x13);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(wakeups, 2);
	zf_ble_test_recycled();
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);
	zassert_equal(interval, 96);
}

ZTEST(ble_gatt, test_name_uses_mac_digits_before_serial_padding)
{
	serial = "50787D173E8D0000";
	zf_ble_gatt_init(true);
	zassert_str_equal(name, "ZF-73E8D");
}

ZTEST(ble_gatt, test_start_failure_is_reported)
{
	enable_result = -EIO;
	zf_ble_gatt_init(true);
	zassert_true(zf_ble_gatt_failed());
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(adv_calls, 0);
}

ZTEST(ble_gatt, test_fast_transition_schedule_failure_is_terminal)
{
	reschedule_result = -EIO;

	zf_ble_gatt_init(true);
	zassert_true(zf_ble_gatt_failed());
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(stop_calls, 1);
}

ZTEST(ble_gatt, test_failed_retry_schedule_is_terminal)
{
	zf_ble_gatt_init(true);
	adv_result = -EIO;
	reschedule_result = -EIO;
	zf_ble_test_slow_down();
	zassert_true(zf_ble_gatt_failed());
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(schedules, 2);
}

ZTEST(ble_gatt, test_cancel_failure_does_not_revive_pending_work)
{
	static uint8_t conn_storage;
	struct bt_conn *conn = (struct bt_conn *)&conn_storage;

	zf_ble_gatt_init(true);
	cancel_result = -EIO;
	zf_ble_test_connected(conn, 0);
	zassert_equal(cancel_calls, 1);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_CONNECTED);
}

ZTEST_SUITE(ble_gatt, NULL, NULL, reset, NULL, NULL);
