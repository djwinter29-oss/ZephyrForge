/*
 * Bluetooth LE peripheral: report mirrors, session unlock, command proofs and the 9-byte control characteristic.
 */
#include "transport/ble_gatt.h"
#include "platform/board.h"
#include <zephyr/sys/util.h>
#include "management/control.h"
#include "management/report_builder.h"
#include "settings/settings.h"
#include "transport/ble_auth.h"
#include "app/runtime.h"
#include "app/version.h"

#include <stdio.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>

LOG_MODULE_REGISTER(zf_ble, LOG_LEVEL_INF);

#if defined(CONFIG_ZF_BLE_GATT_TEST)
extern int zf_ble_test_bt_enable(void);
extern int zf_ble_test_auth_info_cb_register(struct bt_conn_auth_info_cb *cb);
extern int zf_ble_test_bt_set_name(const char *name);
extern int zf_ble_test_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad, size_t ad_len,
				 const struct bt_data *sd, size_t sd_len);
extern int zf_ble_test_adv_stop(void);
extern struct bt_conn *zf_ble_test_conn_ref(struct bt_conn *conn);
extern void zf_ble_test_conn_unref(struct bt_conn *conn);
extern int zf_ble_test_conn_set_security(struct bt_conn *conn, bt_security_t level);
extern int zf_ble_test_work_reschedule(struct k_work_delayable *work, k_timeout_t delay);
extern int zf_ble_test_work_cancel(struct k_work_delayable *work, struct k_work_sync *sync);
extern int zf_ble_test_csrand_get(void *dst, size_t len);
#define ble_bt_enable() zf_ble_test_bt_enable()
#define ble_auth_info_cb_register(cb) zf_ble_test_auth_info_cb_register(cb)
#define ble_bt_set_name(name) zf_ble_test_bt_set_name(name)
#define ble_adv_start(param, ad, ad_len, sd, sd_len) \
	zf_ble_test_adv_start(param, ad, ad_len, sd, sd_len)
#define ble_adv_stop() zf_ble_test_adv_stop()
#define ble_conn_ref(conn) zf_ble_test_conn_ref(conn)
#define ble_conn_unref(conn) zf_ble_test_conn_unref(conn)
#define ble_conn_set_security(conn, level) zf_ble_test_conn_set_security(conn, level)
#define ble_work_reschedule(work, delay) zf_ble_test_work_reschedule(work, delay)
#define ble_work_cancel(work, sync) zf_ble_test_work_cancel(work, sync)
#define ble_csrand_get(dst, len) zf_ble_test_csrand_get(dst, len)
#else
#define ble_bt_enable() bt_enable(NULL)
#define ble_auth_info_cb_register(cb) bt_conn_auth_info_cb_register(cb)
#define ble_bt_set_name(name) bt_set_name(name)
#define ble_adv_start(param, ad, ad_len, sd, sd_len) bt_le_adv_start(param, ad, ad_len, sd, sd_len)
#define ble_adv_stop() bt_le_adv_stop()
#define ble_conn_ref(conn) bt_conn_ref(conn)
#define ble_conn_unref(conn) bt_conn_unref(conn)
#define ble_conn_set_security(conn, level) bt_conn_set_security(conn, level)
#define ble_work_reschedule(work, delay) k_work_reschedule(work, delay)
#define ble_work_cancel(work, sync) k_work_cancel_delayable_sync(work, sync)
#define ble_csrand_get(dst, len) sys_csrand_get(dst, len)
#endif

#define FAST_INTERVAL 96   /* 60 ms */
#define SLOW_INTERVAL 800  /* 500 ms */
#define FAST_PERIOD_MS 30000

#define CHR_NONCE 0x0100u
#define CHR_PROOF 0x0101u

#define ZF_UUID(suffix) BT_UUID_128_ENCODE(0xef5c0000u | (suffix), 0x7c91, 0x4d70, 0x8b32, 0x6e856443f502)
#define ZF_UUID_DECLARE(suffix) BT_UUID_DECLARE_128(ZF_UUID(suffix))

#define NAME_SIZE (sizeof("zf-") - 1 + 5)
#define SNAPSHOT_SIZE ZF_WIRELESS_SIZE

/* The complete name must fit the device-name buffer and one legacy 31-byte scan-response AD element. */
BUILD_ASSERT(NAME_SIZE <= CONFIG_BT_DEVICE_NAME_MAX && NAME_SIZE + 2 <= 31);

static atomic_t state = ATOMIC_INIT(ZF_BLE_OFF);
static atomic_t failed;
static bool slow;
static struct bt_conn *current;
static char name[NAME_SIZE + 1];
static char firmware_revision[] = ZEPHYRFORGE_VERSION;

/* Session state for the single connection; guarded by zf_app_lock(). */
static zf_ble_auth_session_t session;
static const struct bt_gatt_attr *snapshot_attr;
static uint8_t snapshot[SNAPSHOT_SIZE];
static uint16_t snapshot_length;
/* Input-report sequences, one per mirrored report as on USB; index by report ID. */
static uint8_t sequences[ZF_REPORT_BENCHMARK + 1];

static const struct bt_data advertising[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, ZF_UUID(0x0000u)),
};

static struct bt_data scan_response[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, name, NAME_SIZE),
};

static void slow_down(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(slow_work, slow_down);

static int advertise(bool fast)
{
	uint16_t interval = fast ? FAST_INTERVAL : SLOW_INTERVAL;
	struct bt_le_adv_param param = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN, interval, interval, NULL);
	int err = ble_adv_start(&param, advertising, ARRAY_SIZE(advertising), scan_response, ARRAY_SIZE(scan_response));

	if (err == 0) {
		atomic_set(&state, ZF_BLE_ADVERTISING);
		slow = !fast;
		if (fast) {
			(void)ble_work_reschedule(&slow_work, K_MSEC(FAST_PERIOD_MS));
		}
	} else {
		LOG_ERR("Advertising failed: %d", err);
	}
	return err;
}

/*
 * Advertise slow-down and restart, serialized with the connection callbacks by the application lock: a
 * stopped radio with a failed re-start must never leave state claiming the device is advertising. When the
 * radio ends up silent, the work re-runs after the fast period and retries from the truthful OFF state.
 */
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
		(void)ble_work_reschedule(&slow_work, K_MSEC(FAST_PERIOD_MS));
	}
	zf_app_unlock();
}

static void connected(struct bt_conn *conn, uint8_t err)
{
	struct k_work_sync sync;
	int security_err;

	if (err != 0) {
		return;
	}

	/* Synchronize with queued advertising work before changing connection state. */
	(void)ble_work_cancel(&slow_work, &sync);
	zf_app_lock();
	current = ble_conn_ref(conn);
	zf_ble_auth_session_reset(&session);
	snapshot_attr = NULL;
	atomic_set(&state, ZF_BLE_CONNECTED);
	zf_app_unlock();
	security_err = ble_conn_set_security(conn, BT_SECURITY_L2);
	if (security_err != 0) {
		LOG_WRN("Link encryption request failed: %d", security_err);
	} else {
		LOG_INF("Link encryption requested");
	}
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
	zf_ble_auth_session_reset(&session);
	snapshot_attr = NULL;
	atomic_set(&state, ZF_BLE_OFF);
	zf_app_unlock();
	zf_app_wakeup();
	LOG_INF("Central disconnected (0x%02x)", reason);
}

static void security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err err)
{
	ARG_UNUSED(conn);
	if (err != BT_SECURITY_ERR_SUCCESS) {
		LOG_WRN("Link security failed: %s (%u)", bt_security_err_to_str(err), (unsigned int)err);
	} else {
		LOG_INF("Link security level %u", (unsigned int)level);
	}
}

static void pairing_complete(struct bt_conn *conn, bool bonded)
{
	ARG_UNUSED(conn);
	LOG_INF("Pairing complete (bonded %u)", (unsigned int)bonded);
}

static void pairing_failed(struct bt_conn *conn, enum bt_security_err reason)
{
	ARG_UNUSED(conn);
	LOG_WRN("Pairing failed (security error %u)", (unsigned int)reason);
}

static struct bt_conn_auth_info_cb auth_info_callbacks = {
	.pairing_complete = pairing_complete,
	.pairing_failed = pairing_failed,
};

/* The connection object is free again, so connectable advertising can restart. */
static void recycled(void)
{
	zf_app_lock();
	if (atomic_get(&state) == ZF_BLE_OFF && !atomic_get(&failed) && name[0] != '\0') {
		if (advertise(true) != 0) {
			(void)ble_work_reschedule(&slow_work, K_MSEC(FAST_PERIOD_MS));
		}
	}
	zf_app_unlock();
}

BT_CONN_CB_DEFINE(conn_callbacks) = {
	.connected = connected,
	.disconnected = disconnected,
	.security_changed = security_changed,
	.recycled = recycled,
};

static uint16_t build(uint16_t chr, uint8_t *out)
{
	if (chr == ZF_REPORT_CONTROL) {
		zf_control_ble_get(out);
		return ZF_BLE_CONTROL_SIZE;
	}
	if (chr == CHR_NONCE) {
		int err = ble_csrand_get(out, ZF_BLE_AUTH_NONCE_SIZE);

		if (err != 0) {
			session.nonce_valid = false;
			session.proof_staged = false;
			memset(session.nonce, 0, sizeof(session.nonce));
			memset(session.proof, 0, sizeof(session.proof));
			LOG_ERR("Challenge random source failed: %d", err);
			return 0;
		}
		zf_ble_auth_set_nonce(&session, out);
		return ZF_BLE_AUTH_NONCE_SIZE;
	}
	if (chr == ZF_REPORT_TELEMETRY || chr == ZF_REPORT_STORAGE || chr == ZF_REPORT_BENCHMARK) {
		return zf_management_report_build(chr, ++sequences[chr], out);
	}
	switch (chr) {
	case ZF_REPORT_IDENTITY:
	case ZF_REPORT_CONFIG:
	case ZF_REPORT_MEMORY:
	case ZF_REPORT_WIRELESS:
		return zf_management_report_build(chr, 0, out);
	default:
		return 0;
	}
}

static bool open_while_locked(uint16_t chr)
{
	return chr == ZF_REPORT_IDENTITY || chr == CHR_NONCE;
}

static ssize_t read_report(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len,
			   uint16_t offset)
{
	uint16_t chr = (uint16_t)POINTER_TO_UINT(attr->user_data);
	ssize_t result;

	ARG_UNUSED(conn);
	zf_app_lock();
	/* Authorize and capture offset zero as one snapshot against session changes. */
	if (!session.unlocked && !open_while_locked(chr)) {
		result = BT_GATT_ERR(ZF_ATT_ERR_REJECTED);
	} else if (offset == 0) {
		snapshot_length = build(chr, snapshot);
		if (snapshot_length == 0) {
			snapshot_attr = NULL;
			result = BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
		} else {
			snapshot_attr = attr;
			result = MIN(len, snapshot_length);
			memcpy(buf, snapshot, result);
		}
	} else if (snapshot_attr != attr || offset > snapshot_length) {
		result = BT_GATT_ERR(ZF_ATT_ERR_INVALID_OFFSET);
	} else {
		result = MIN(len, snapshot_length - offset);
		memcpy(buf, snapshot + offset, result);
	}
	zf_app_unlock();
	return result;
}

static ssize_t write_proof(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf, uint16_t len,
			   uint16_t offset, uint8_t flags)
{
	uint8_t err;

	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	if (offset != 0 || (flags & (BT_GATT_WRITE_FLAG_PREPARE | BT_GATT_WRITE_FLAG_CMD))) {
		return BT_GATT_ERR(BT_ATT_ERR_NOT_SUPPORTED);
	}
	zf_app_lock();
	err = zf_ble_auth_write_proof(&session, buf, len, k_uptime_get());
	zf_app_unlock();
	return err ? BT_GATT_ERR(err) : len;
}

static ssize_t write_control(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf, uint16_t len,
			     uint16_t offset, uint8_t flags)
{
	uint8_t err;

	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	if (offset != 0 || (flags & (BT_GATT_WRITE_FLAG_PREPARE | BT_GATT_WRITE_FLAG_CMD))) {
		return BT_GATT_ERR(BT_ATT_ERR_NOT_SUPPORTED);
	}
	zf_app_lock();
	err = zf_ble_auth_control_write(&session, buf, len, k_uptime_get());
	zf_app_unlock();
	return err ? BT_GATT_ERR(err) : len;
}

static ssize_t read_text(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf, uint16_t len,
			 uint16_t offset)
{
	const char *text = attr->user_data;

	return bt_gatt_attr_read(conn, attr, buf, len, offset, text, strlen(text));
}

#define REPORT_CHR(suffix)                                                                                    \
	BT_GATT_CHARACTERISTIC(ZF_UUID_DECLARE(suffix), BT_GATT_CHRC_READ, BT_GATT_PERM_READ_ENCRYPT, read_report,   \
			       NULL, UINT_TO_POINTER(suffix))

BT_GATT_SERVICE_DEFINE(zephyrforge_service,
	BT_GATT_PRIMARY_SERVICE(ZF_UUID_DECLARE(0x0000u)),
	REPORT_CHR(ZF_REPORT_IDENTITY),
	REPORT_CHR(ZF_REPORT_CONFIG),
	REPORT_CHR(ZF_REPORT_MEMORY),
	REPORT_CHR(ZF_REPORT_TELEMETRY),
	REPORT_CHR(ZF_REPORT_STORAGE),
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	REPORT_CHR(ZF_REPORT_BENCHMARK),
#endif
	REPORT_CHR(ZF_REPORT_WIRELESS),
	BT_GATT_CHARACTERISTIC(ZF_UUID_DECLARE(ZF_REPORT_CONTROL), BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE,
			       BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT, read_report, write_control,
			       UINT_TO_POINTER(ZF_REPORT_CONTROL)),
	REPORT_CHR(CHR_NONCE),
	BT_GATT_CHARACTERISTIC(ZF_UUID_DECLARE(CHR_PROOF), BT_GATT_CHRC_WRITE, BT_GATT_PERM_WRITE_ENCRYPT, NULL, write_proof,
			       NULL));

BT_GATT_SERVICE_DEFINE(device_information,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_DIS),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MANUFACTURER_NAME, BT_GATT_CHRC_READ, BT_GATT_PERM_READ, read_text, NULL,
			       "ZephyrForge"),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_FIRMWARE_REVISION, BT_GATT_CHRC_READ, BT_GATT_PERM_READ, read_text, NULL,
			       firmware_revision));

void zf_ble_gatt_init(bool enabled)
{
	uint8_t key[ZF_BLE_KEY_SIZE];
	int err;

	if (!enabled) {
		return;
	}
	zf_app_lock();
	if (!zf_settings_ble_key_configured()) {
		zf_app_unlock();
		LOG_WRN("Bluetooth is enabled but no Control key is saved; Bluetooth stays off");
		return;
	}
	zf_settings_ble_key(key);
	zf_ble_auth_init(key, zf_board_uid());
	memset(key, 0, sizeof(key));
	zf_ble_auth_session_reset(&session);
	zf_app_unlock();

	err = ble_bt_enable();
	if (err == 0) {
		err = ble_auth_info_cb_register(&auth_info_callbacks);
	}
	if (err == 0) {
		(void)snprintf(name, sizeof(name), "zf-%.5s", zf_board_serial());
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
void zf_ble_test_connected(struct bt_conn *conn, uint8_t err)
{
	connected(conn, err);
}

void zf_ble_test_disconnected(struct bt_conn *conn, uint8_t reason)
{
	disconnected(conn, reason);
}

void zf_ble_test_recycled(void)
{
	recycled();
}

void zf_ble_test_slow_down(void)
{
	slow_down(NULL);
}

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
	memset(snapshot, 0, sizeof(snapshot));
	memset(sequences, 0, sizeof(sequences));
	snapshot_length = 0;
	snapshot_attr = NULL;
	zf_ble_auth_session_reset(&session);
	zf_ble_auth_init(NULL, zf_board_uid());
}

size_t zf_ble_test_service_attr_count(void)
{
	return ARRAY_SIZE(attr_zephyrforge_service);
}
#endif
