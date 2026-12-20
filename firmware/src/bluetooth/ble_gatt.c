/* Bluetooth LE peripheral exposing standard device information only. */
#include "bluetooth/ble_gatt.h"
#include "platform/board/board.h"
#include "app/runtime.h"
#include "app/version.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(zf_ble, LOG_LEVEL_INF);

#if defined(CONFIG_ZF_BLE_GATT_TEST)
extern int zf_ble_test_bt_enable(void);
extern int zf_ble_test_bt_set_name(const char *name);
extern int zf_ble_test_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad, size_t ad_len,
				 const struct bt_data *sd, size_t sd_len);
extern int zf_ble_test_adv_stop(void);
extern struct bt_conn *zf_ble_test_conn_ref(struct bt_conn *conn);
extern void zf_ble_test_conn_unref(struct bt_conn *conn);
extern int zf_ble_test_work_reschedule(struct k_work_delayable *work, k_timeout_t delay);
extern int zf_ble_test_work_cancel(struct k_work_delayable *work, struct k_work_sync *sync);
#define ble_bt_enable() zf_ble_test_bt_enable()
#define ble_bt_set_name(name) zf_ble_test_bt_set_name(name)
#define ble_adv_start(param, ad, ad_len, sd, sd_len) zf_ble_test_adv_start(param, ad, ad_len, sd, sd_len)
#define ble_adv_stop() zf_ble_test_adv_stop()
#define ble_conn_ref(conn) zf_ble_test_conn_ref(conn)
#define ble_conn_unref(conn) zf_ble_test_conn_unref(conn)
#define ble_work_reschedule(work, delay) zf_ble_test_work_reschedule(work, delay)
#define ble_work_cancel(work, sync) zf_ble_test_work_cancel(work, sync)
#else
#define ble_bt_enable() bt_enable(NULL)
#define ble_bt_set_name(name) bt_set_name(name)
#define ble_adv_start(param, ad, ad_len, sd, sd_len) bt_le_adv_start(param, ad, ad_len, sd, sd_len)
#define ble_adv_stop() bt_le_adv_stop()
#define ble_conn_ref(conn) bt_conn_ref(conn)
#define ble_conn_unref(conn) bt_conn_unref(conn)
#define ble_work_reschedule(work, delay) k_work_reschedule(work, delay)
#define ble_work_cancel(work, sync) k_work_cancel_delayable_sync(work, sync)
#endif

#define FAST_INTERVAL 96
#define SLOW_INTERVAL 800
#define FAST_PERIOD_MS 30000
#define SERIAL_NAME_LENGTH 5
/* The ESP32-S3 serial ends with four zero-padding digits after the six-byte MAC. */
#define SERIAL_NAME_OFFSET (12 - SERIAL_NAME_LENGTH)
#define NAME_SIZE (sizeof(CONFIG_ZF_BLE_DEVICE_NAME_PREFIX) - 1 + 1 + SERIAL_NAME_LENGTH)

BUILD_ASSERT(sizeof(CONFIG_ZF_BLE_DEVICE_NAME_PREFIX) > 1);
BUILD_ASSERT(SERIAL_NAME_OFFSET + SERIAL_NAME_LENGTH <= 2 * ZF_UID_SIZE);
BUILD_ASSERT(NAME_SIZE <= CONFIG_BT_DEVICE_NAME_MAX && NAME_SIZE + 2 <= 31);

static atomic_t state = ATOMIC_INIT(ZF_BLE_OFF);
static atomic_t failed;
static bool slow;
static struct bt_conn *current;
static char name[NAME_SIZE + 1];
static char manufacturer_name[] = CONFIG_ZF_BLE_MANUFACTURER_NAME;
static char model_number[] = CONFIG_ZF_BLE_MODEL_NUMBER;
static char firmware_revision[] = ZEPHYRFORGE_VERSION;

static const struct bt_data advertising[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
};
static struct bt_data scan_response[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, name, NAME_SIZE),
};

static void slow_down(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(slow_work, slow_down);

static int schedule_slow_transition(void)
{
	int err = ble_work_reschedule(&slow_work, K_MSEC(FAST_PERIOD_MS));

	if (err < 0) {
		atomic_set(&failed, 1);
		LOG_ERR("Advertising transition scheduling failed: %d", err);
	}
	return err;
}

static int advertise(bool fast)
{
	uint16_t interval = fast ? FAST_INTERVAL : SLOW_INTERVAL;
	struct bt_le_adv_param param = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN, interval, interval, NULL);
	int err = ble_adv_start(&param, advertising, ARRAY_SIZE(advertising), scan_response, ARRAY_SIZE(scan_response));

	if (err == 0) {
		atomic_set(&state, ZF_BLE_ADVERTISING);
		slow = !fast;
		if (fast) {
			err = schedule_slow_transition();
			if (err < 0 && ble_adv_stop() == 0) {
				atomic_set(&state, ZF_BLE_OFF);
			}
		}
	} else {
		LOG_ERR("Advertising failed: %d", err);
	}
	return err;
}

/* A failed restart must leave the reported state off until a retry succeeds. */
static void slow_down(struct k_work *work)
{
	ARG_UNUSED(work);
	int err = 0;

	zf_app_lock();
	switch (atomic_get(&state)) {
	case ZF_BLE_ADVERTISING:
		if (!slow) {
			if (ble_adv_stop() == 0) {
				atomic_set(&state, ZF_BLE_OFF);
				err = advertise(false);
			} else {
				err = -EIO;
			}
		}
		break;
	case ZF_BLE_OFF:
		if (!atomic_get(&failed) && name[0] != '\0') {
			err = advertise(false);
		}
		break;
	default:
		break;
	}
	if (err != 0) {
		(void)schedule_slow_transition();
	}
	zf_app_unlock();
}

static void connected(struct bt_conn *conn, uint8_t err)
{
	struct k_work_sync sync;

	if (err != 0) {
		return;
	}
	(void)ble_work_cancel(&slow_work, &sync);
	zf_app_lock();
	current = ble_conn_ref(conn);
	atomic_set(&state, ZF_BLE_CONNECTED);
	zf_app_unlock();
	zf_app_wakeup();
	LOG_INF("Central connected");
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	zf_app_lock();
	if (current == conn) {
		ble_conn_unref(current);
		current = NULL;
	}
	atomic_set(&state, ZF_BLE_OFF);
	zf_app_unlock();
	zf_app_wakeup();
	LOG_INF("Central disconnected (0x%02x)", reason);
}

static void recycled(void)
{
	zf_app_lock();
	if (atomic_get(&state) == ZF_BLE_OFF && !atomic_get(&failed) && name[0] != '\0') {
		if (advertise(true) != 0 && !atomic_get(&failed)) {
			(void)schedule_slow_transition();
		}
	}
	zf_app_unlock();
}

BT_CONN_CB_DEFINE(conn_callbacks) = {
	.connected = connected,
	.disconnected = disconnected,
	.recycled = recycled,
};

static ssize_t read_text(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len,
			 uint16_t offset)
{
	const char *text = attr->user_data;

	return bt_gatt_attr_read(conn, attr, buf, len, offset, text, strlen(text));
}

BT_GATT_SERVICE_DEFINE(device_information,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_DIS),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MANUFACTURER_NAME, BT_GATT_CHRC_READ, BT_GATT_PERM_READ, read_text, NULL,
			       manufacturer_name),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MODEL_NUMBER, BT_GATT_CHRC_READ, BT_GATT_PERM_READ, read_text, NULL,
			       model_number),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_FIRMWARE_REVISION, BT_GATT_CHRC_READ, BT_GATT_PERM_READ, read_text, NULL,
			       firmware_revision));

void zf_ble_gatt_init(bool enabled)
{
	int err;

	if (!enabled) {
		return;
	}
	err = ble_bt_enable();
	if (err == 0) {
		(void)snprintf(name, sizeof(name), "%s-%.*s", CONFIG_ZF_BLE_DEVICE_NAME_PREFIX,
			       SERIAL_NAME_LENGTH, zf_board_serial() + SERIAL_NAME_OFFSET);
		err = ble_bt_set_name(name);
	}
	if (err == 0) {
		err = advertise(true);
	}
	if (err != 0) {
		atomic_set(&failed, 1);
		LOG_ERR("Bluetooth start failed: %d", err);
	}
}

uint8_t zf_ble_gatt_state(void)
{
	return (uint8_t)atomic_get(&state);
}

bool zf_ble_gatt_failed(void)
{
	return atomic_get(&failed) != 0;
}

#if defined(CONFIG_ZF_BLE_GATT_TEST)
void zf_ble_test_connected(struct bt_conn *conn, uint8_t err) { connected(conn, err); }
void zf_ble_test_disconnected(struct bt_conn *conn, uint8_t reason) { disconnected(conn, reason); }
void zf_ble_test_recycled(void) { recycled(); }
void zf_ble_test_slow_down(void) { slow_down(NULL); }
void zf_ble_test_reset_state(void)
{
	if (current != NULL) {
		ble_conn_unref(current);
		current = NULL;
	}
	atomic_set(&state, ZF_BLE_OFF);
	atomic_clear(&failed);
	slow = false;
	memset(name, 0, sizeof(name));
}
#endif
