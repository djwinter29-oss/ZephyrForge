#include "management/control.h"
#include "protocol/management_protocol.h"
#include "transport/ble_auth.h"
#include "transport/ble_gatt.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#define CHR_NONCE 0x0100u
#define CHR_PROOF 0x0101u
#define MAX_REPORT_SIZE ZF_WIRELESS_SIZE

extern const struct bt_gatt_attr attr_zephyrforge_service[];

void zf_ble_test_connected(struct bt_conn *conn, uint8_t err);
void zf_ble_test_disconnected(struct bt_conn *conn, uint8_t reason);
void zf_ble_test_recycled(void);
void zf_ble_test_slow_down(void);
void zf_ble_test_reset_state(void);
size_t zf_ble_test_service_attr_count(void);

static bool key_configured;
static uint8_t control_key[ZF_BLE_AUTH_KEY_SIZE];
static uint8_t uid[ZF_UID_SIZE];
static char serial[] = "0011223344556677";
static uint8_t report_data[ZF_REPORT_WIRELESS + 1][MAX_REPORT_SIZE];

static int bt_enable_result;
static int auth_info_register_result;
static struct bt_conn_auth_info_cb *auth_info;
static int bt_set_name_result;
static int adv_stop_result;
static int adv_start_results[8];
static unsigned int adv_start_result_count;
static unsigned int adv_start_result_index;
static unsigned int bt_enable_calls;
static unsigned int bt_set_name_calls;
static unsigned int adv_start_calls;
static unsigned int adv_stop_calls;
static unsigned int conn_ref_calls;
static unsigned int conn_unref_calls;
static unsigned int security_calls;
static int security_result;
static struct bt_conn *security_conn;
static bt_security_t security_level;
static unsigned int cancel_calls;
static unsigned int reschedule_calls;
static unsigned int wakeup_calls;
static bool app_lock_held;
static bool advertising_under_lock;
static bool advertising_name_valid;
static struct bt_conn *last_conn_ref;
static struct bt_conn *last_conn_unref;
static uint16_t last_adv_interval;
static char advertised_name[32];
static int random_result;
static uint8_t random_seed;

static struct bt_conn *fake_conn(void)
{
	static uint8_t storage;

	return (struct bt_conn *)&storage;
}

int zf_ble_test_bt_enable(void)
{
	++bt_enable_calls;
	return bt_enable_result;
}

int zf_ble_test_auth_info_cb_register(struct bt_conn_auth_info_cb *cb)
{
	auth_info = cb;
	return auth_info_register_result;
}

int zf_ble_test_bt_set_name(const char *name)
{
	++bt_set_name_calls;
	(void)snprintf(advertised_name, sizeof(advertised_name), "%s", name);
	return bt_set_name_result;
}

int zf_ble_test_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad, size_t ad_len,
			  const struct bt_data *sd, size_t sd_len)
{
	ARG_UNUSED(ad);
	ARG_UNUSED(sd);
	advertising_under_lock |= app_lock_held;
	advertising_name_valid = ad_len == 2 && sd_len == 1;
	last_adv_interval = param->interval_min;
	++adv_start_calls;
	if (adv_start_result_index < adv_start_result_count) {
		return adv_start_results[adv_start_result_index++];
	}
	return 0;
}

int zf_ble_test_adv_stop(void)
{
	++adv_stop_calls;
	return adv_stop_result;
}

struct bt_conn *zf_ble_test_conn_ref(struct bt_conn *conn)
{
	++conn_ref_calls;
	last_conn_ref = conn;
	return conn;
}

void zf_ble_test_conn_unref(struct bt_conn *conn)
{
	++conn_unref_calls;
	last_conn_unref = conn;
}

int zf_ble_test_conn_set_security(struct bt_conn *conn, bt_security_t level)
{
	zassert_false(app_lock_held);
	++security_calls;
	security_conn = conn;
	security_level = level;
	return security_result;
}

int zf_ble_test_work_reschedule(struct k_work_delayable *work, k_timeout_t delay)
{
	ARG_UNUSED(work);
	ARG_UNUSED(delay);
	++reschedule_calls;
	return 1;
}

int zf_ble_test_work_cancel(struct k_work_delayable *work, struct k_work_sync *sync)
{
	ARG_UNUSED(work);
	ARG_UNUSED(sync);
	++cancel_calls;
	return 0;
}

int zf_ble_test_csrand_get(void *dst, size_t len)
{
	if (random_result != 0) {
		return random_result;
	}
	for (size_t i = 0; i < len; ++i) {
		((uint8_t *)dst)[i] = (uint8_t)(random_seed + i);
	}
	++random_seed;
	return 0;
}

bool zf_settings_ble_key_configured(void)
{
	return key_configured;
}

void zf_settings_ble_key(uint8_t out[ZF_BLE_AUTH_KEY_SIZE])
{
	memcpy(out, control_key, ZF_BLE_AUTH_KEY_SIZE);
}

const uint8_t *zf_board_uid(void)
{
	return uid;
}

const char *zf_board_serial(void)
{
	return serial;
}

void zf_app_lock(void)
{
	zassert_false(app_lock_held, "application lock must not be recursively acquired");
	app_lock_held = true;
}

void zf_app_unlock(void)
{
	zassert_true(app_lock_held);
	app_lock_held = false;
}

void zf_app_wakeup(void)
{
	++wakeup_calls;
}

uint16_t zf_management_report_size(uint8_t id)
{
	switch (id) {
	case ZF_REPORT_IDENTITY:
		return ZF_IDENTITY_SIZE;
	case ZF_REPORT_CONFIG:
		return ZF_CONFIG_SIZE;
	case ZF_REPORT_MEMORY:
		return ZF_MEMORY_SIZE;
	case ZF_REPORT_TELEMETRY:
		return ZF_TELEMETRY_SIZE;
	case ZF_REPORT_STORAGE:
		return ZF_STORAGE_SIZE;
	case ZF_REPORT_BENCHMARK:
		return ZF_BENCHMARK_SIZE;
	case ZF_REPORT_WIRELESS:
		return ZF_WIRELESS_SIZE;
	default:
		return 0;
	}
}

uint16_t zf_management_report_build(uint8_t id, uint8_t sequence, uint8_t *out)
{
	uint16_t size = zf_management_report_size(id);

	if (size == 0) {
		return 0;
	}
	memcpy(out, report_data[id], size);
	out[0] = 1;
	if (id == ZF_REPORT_TELEMETRY || id == ZF_REPORT_STORAGE || id == ZF_REPORT_BENCHMARK) {
		out[1] = sequence;
	}
	return size;
}

void zf_control_ble_get(uint8_t out[ZF_BLE_CONTROL_SIZE])
{
	memset(out, 0, ZF_BLE_CONTROL_SIZE);
}

bool zf_control_ble_envelope(const uint8_t *request, size_t size)
{
	ARG_UNUSED(request);
	ARG_UNUSED(size);
	return false;
}

bool zf_control_ble_busy(void)
{
	return false;
}

bool zf_control_ble_proof_required(uint8_t opcode)
{
	ARG_UNUSED(opcode);
	return false;
}

bool zf_control_ble_execute(const uint8_t request[ZF_BLE_CONTROL_SIZE], int64_t now)
{
	ARG_UNUSED(request);
	ARG_UNUSED(now);
	return false;
}

static const struct bt_gatt_attr *find_read_attr(uint16_t characteristic)
{
	for (size_t i = 0; i < zf_ble_test_service_attr_count(); ++i) {
		const struct bt_gatt_attr *attr = &attr_zephyrforge_service[i];

		if (attr->read != NULL && attr->user_data != NULL &&
		    POINTER_TO_UINT(attr->user_data) == characteristic) {
			return attr;
		}
	}
	return NULL;
}

static const struct bt_gatt_attr *find_proof_attr(void)
{
	static const struct bt_uuid_128 proof_uuid = BT_UUID_INIT_128(
		BT_UUID_128_ENCODE(0xef5c0101u, 0x7c91, 0x4d70, 0x8b32, 0x6e856443f502));

	for (size_t i = 0; i < zf_ble_test_service_attr_count(); ++i) {
		const struct bt_gatt_attr *attr = &attr_zephyrforge_service[i];

		if (attr->write != NULL && bt_uuid_cmp(attr->uuid, &proof_uuid.uuid) == 0) {
			return attr;
		}
	}
	return NULL;
}

static void reset_test_state(void *fixture)
{
	ARG_UNUSED(fixture);
	zf_ble_test_reset_state();
	key_configured = false;
	memset(control_key, 0x31, sizeof(control_key));
	for (size_t i = 0; i < sizeof(uid); ++i) {
		uid[i] = (uint8_t)(0x20 + i);
	}
	memset(report_data, 0, sizeof(report_data));
	bt_enable_result = 0;
	auth_info_register_result = 0;
	auth_info = NULL;
	bt_set_name_result = 0;
	adv_stop_result = 0;
	memset(adv_start_results, 0, sizeof(adv_start_results));
	adv_start_result_count = 0;
	adv_start_result_index = 0;
	bt_enable_calls = 0;
	bt_set_name_calls = 0;
	adv_start_calls = 0;
	adv_stop_calls = 0;
	conn_ref_calls = 0;
	conn_unref_calls = 0;
	security_calls = 0;
	security_result = 0;
	security_conn = NULL;
	security_level = BT_SECURITY_L1;
	cancel_calls = 0;
	reschedule_calls = 0;
	wakeup_calls = 0;
	app_lock_held = false;
	advertising_under_lock = false;
	advertising_name_valid = false;
	last_conn_ref = NULL;
	last_conn_unref = NULL;
	last_adv_interval = 0;
	memset(advertised_name, 0, sizeof(advertised_name));
	random_result = 0;
	random_seed = 0xA0;
}

static void unlock_session(void)
{
	const struct bt_gatt_attr *nonce_attr = find_read_attr(CHR_NONCE);
	const struct bt_gatt_attr *proof_attr = find_proof_attr();
	uint8_t nonce[ZF_BLE_AUTH_NONCE_SIZE];
	uint8_t proof[ZF_BLE_AUTH_PROOF_SIZE];
	static const uint8_t session_request[] = {'S', 'E', 'S', 'S', 'I', 'O', 'N', '0', '1'};

	zassert_not_null(nonce_attr);
	zassert_not_null(proof_attr);
	zassert_equal(nonce_attr->read(NULL, nonce_attr, nonce, sizeof(nonce), 0), sizeof(nonce));
	zf_ble_auth_proof(control_key, nonce, uid, session_request, sizeof(session_request), proof);
	zassert_equal(proof_attr->write(NULL, proof_attr, proof, sizeof(proof), 0, 0), sizeof(proof));
}

ZTEST(ble_gatt, test_startup_advertising_retry_and_connection_lifecycle)
{
	zf_ble_gatt_init(false);
	zassert_equal(bt_enable_calls, 0);
	zf_ble_gatt_init(true);
	zassert_equal(bt_enable_calls, 0);
	zassert_false(zf_ble_gatt_failed());

	key_configured = true;
	adv_start_results[0] = 0;
	adv_start_results[1] = -EIO;
	adv_start_results[2] = 0;
	adv_start_result_count = 3;
	zf_ble_gatt_init(true);
	zassert_equal(bt_enable_calls, 1);
	zassert_equal(bt_set_name_calls, 1);
	zassert_str_equal(advertised_name, "zf-00112");
	zassert_equal(adv_start_calls, 1);
	zassert_true(advertising_name_valid);
	zassert_equal(last_adv_interval, 96);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);

	unsigned int scheduled_before_slowdown = reschedule_calls;
	zf_ble_test_slow_down();
	zassert_equal(adv_stop_calls, 1);
	zassert_equal(adv_start_calls, 2);
	zassert_equal(last_adv_interval, 800);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(reschedule_calls, scheduled_before_slowdown + 1);
	zf_ble_test_slow_down();
	zassert_equal(adv_start_calls, 3);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);
	zassert_true(advertising_under_lock);

	struct bt_conn *conn = fake_conn();
	zf_ble_test_connected(conn, 0x3e);
	zassert_equal(security_calls, 0);
	zf_ble_test_connected(conn, 0);
	zassert_equal(security_calls, 1);
	zassert_equal(security_conn, conn);
	zassert_equal(security_level, BT_SECURITY_L2);
	zassert_equal(cancel_calls, 1);
	zassert_equal(conn_ref_calls, 1);
	zassert_equal(last_conn_ref, conn);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_CONNECTED);
	zassert_equal(wakeup_calls, 1);
	zassert_not_null(auth_info);
	auth_info->pairing_complete(conn, false);
	auth_info->pairing_failed(conn, BT_SECURITY_ERR_AUTH_FAIL);

	const struct bt_gatt_attr *config = find_read_attr(ZF_REPORT_CONFIG);
	uint8_t out[ZF_CONFIG_SIZE];
	zassert_not_null(config);
	zassert_equal(config->read(conn, config, out, sizeof(out), 0), BT_GATT_ERR(ZF_ATT_ERR_REJECTED));
	unlock_session();
	zassert_equal(config->read(conn, config, out, sizeof(out), 0), sizeof(out));

	zf_ble_test_disconnected(conn, 0x13);
	zassert_equal(conn_unref_calls, 1);
	zassert_equal(last_conn_unref, conn);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(wakeup_calls, 2);
	zassert_equal(config->read(conn, config, out, sizeof(out), 0), BT_GATT_ERR(ZF_ATT_ERR_REJECTED));
	zf_ble_test_recycled();
	zassert_equal(adv_start_calls, 4);
	zassert_equal(last_adv_interval, 96);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_ADVERTISING);
}

ZTEST(ble_gatt, test_pairing_callback_registration_failure_stops_startup)
{
	key_configured = true;
	auth_info_register_result = -EIO;
	zf_ble_gatt_init(true);
	zassert_true(zf_ble_gatt_failed());
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_OFF);
	zassert_equal(adv_start_calls, 0);
}

ZTEST(ble_gatt, test_encryption_request_failure_keeps_management_locked)
{
	key_configured = true;
	zf_ble_gatt_init(true);
	security_result = -EIO;
	zf_ble_test_connected(fake_conn(), 0);
	zassert_equal(security_calls, 1);
	zassert_equal(zf_ble_gatt_state(), ZF_BLE_CONNECTED);
	const struct bt_gatt_attr *config = find_read_attr(ZF_REPORT_CONFIG);
	uint8_t out[ZF_CONFIG_SIZE];

	zassert_not_null(config);
	zassert_equal(config->read(fake_conn(), config, out, sizeof(out), 0), BT_GATT_ERR(ZF_ATT_ERR_REJECTED));
}

ZTEST(ble_gatt, test_management_values_require_encryption)
{
	zassert_not_null(find_read_attr(ZF_REPORT_IDENTITY));
	zassert_not_null(find_proof_attr());
	for (size_t i = 0; i < zf_ble_test_service_attr_count(); ++i) {
		const struct bt_gatt_attr *attr = &attr_zephyrforge_service[i];

		if (attr->uuid->type != BT_UUID_TYPE_128) {
			continue;
		}
		if (attr->read != NULL) {
			zassert_true(attr->perm & BT_GATT_PERM_READ_ENCRYPT);
			zassert_false(attr->perm & BT_GATT_PERM_READ);
		}
		if (attr->write != NULL) {
			zassert_true(attr->perm & BT_GATT_PERM_WRITE_ENCRYPT);
			zassert_false(attr->perm & BT_GATT_PERM_WRITE);
		}
	}
}

ZTEST(ble_gatt, test_long_read_uses_one_snapshot_and_rejects_bad_offsets)
{
	key_configured = true;
	zf_ble_gatt_init(true);
	zf_ble_test_connected(fake_conn(), 0);
	unlock_session();

	for (size_t i = 0; i < ZF_WIRELESS_SIZE; ++i) {
		report_data[ZF_REPORT_WIRELESS][i] = (uint8_t)(0x40 + i);
	}
	uint8_t expected[ZF_WIRELESS_SIZE];
	memcpy(expected, report_data[ZF_REPORT_WIRELESS], sizeof(expected));
	expected[0] = 1;
	const struct bt_gatt_attr *wireless = find_read_attr(ZF_REPORT_WIRELESS);
	const struct bt_gatt_attr *telemetry = find_read_attr(ZF_REPORT_TELEMETRY);
	uint8_t chunk[13];

	zassert_not_null(wireless);
	zassert_not_null(telemetry);
	zassert_equal(wireless->read(NULL, wireless, chunk, sizeof(chunk), 0), sizeof(chunk));
	zassert_mem_equal(chunk, expected, sizeof(chunk));
	memset(report_data[ZF_REPORT_WIRELESS], 0xEE, ZF_WIRELESS_SIZE);

	zassert_equal(wireless->read(NULL, wireless, chunk, sizeof(chunk), sizeof(chunk)), sizeof(chunk));
	zassert_mem_equal(chunk, expected + sizeof(chunk), sizeof(chunk));
	ssize_t wrong_handle_result = telemetry->read(NULL, telemetry, chunk, sizeof(chunk), sizeof(chunk));
	zassert_equal(wrong_handle_result, BT_GATT_ERR(ZF_ATT_ERR_INVALID_OFFSET),
		      "wrong-handle read returned %d", (int)wrong_handle_result);
	ssize_t out_of_bounds_result =
		wireless->read(NULL, wireless, chunk, sizeof(chunk), ZF_WIRELESS_SIZE + 1);
	zassert_equal(out_of_bounds_result, BT_GATT_ERR(ZF_ATT_ERR_INVALID_OFFSET),
		      "out-of-bounds read returned %d", (int)out_of_bounds_result);
}

ZTEST(ble_gatt, test_nonce_random_failure_rejects_read_and_invalidates_previous_challenge)
{
	key_configured = true;
	zf_ble_gatt_init(true);
	zf_ble_test_connected(fake_conn(), 0);
	const struct bt_gatt_attr *nonce_attr = find_read_attr(CHR_NONCE);
	const struct bt_gatt_attr *proof_attr = find_proof_attr();
	uint8_t nonce[ZF_BLE_AUTH_NONCE_SIZE];
	uint8_t proof[ZF_BLE_AUTH_PROOF_SIZE];
	static const uint8_t session_request[] = {'S', 'E', 'S', 'S', 'I', 'O', 'N', '0', '1'};

	zassert_not_null(nonce_attr);
	zassert_not_null(proof_attr);
	zassert_equal(nonce_attr->read(NULL, nonce_attr, nonce, sizeof(nonce), 0), sizeof(nonce));
	zf_ble_auth_proof(control_key, nonce, uid, session_request, sizeof(session_request), proof);
	random_result = -EIO;
	zassert_equal(nonce_attr->read(NULL, nonce_attr, nonce, sizeof(nonce), 0), BT_GATT_ERR(BT_ATT_ERR_UNLIKELY));
	ssize_t rejected = proof_attr->write(NULL, proof_attr, proof, sizeof(proof), 0, 0);

	zassert_equal(rejected, BT_GATT_ERR(ZF_ATT_ERR_UNAVAILABLE), "stale proof result %d", (int)rejected);
	zassert_equal(nonce_attr->read(NULL, nonce_attr, nonce, sizeof(nonce), 1),
		      BT_GATT_ERR(ZF_ATT_ERR_INVALID_OFFSET));

	random_result = 0;
	unlock_session();
	random_result = -EIO;
	zassert_equal(nonce_attr->read(NULL, nonce_attr, nonce, sizeof(nonce), 0), BT_GATT_ERR(BT_ATT_ERR_UNLIKELY));
	const struct bt_gatt_attr *config = find_read_attr(ZF_REPORT_CONFIG);
	uint8_t out[ZF_CONFIG_SIZE];

	zassert_not_null(config);
	zassert_equal(config->read(NULL, config, out, sizeof(out), 0), sizeof(out));
}

ZTEST_SUITE(ble_gatt, NULL, NULL, reset_test_state, NULL, NULL);
