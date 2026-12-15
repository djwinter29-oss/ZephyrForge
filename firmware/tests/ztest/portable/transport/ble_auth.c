#include <zephyr/ztest.h>
#include <zephyr/fff.h>
#include "transport/ble_auth.h"
#include "transport/sha256.h"
#include "management/control.h"

#include <string.h>

static uint8_t key[ZF_BLE_AUTH_KEY_SIZE];
static uint8_t nonce[ZF_BLE_AUTH_NONCE_SIZE];
static uint8_t uid[ZF_BLE_AUTH_UID_SIZE];
static const uint8_t reboot_request[] = {0x01, 0x07, 0x02, 0x01, 0, 0, 0, 0, 0};
static const uint8_t session_proof[] = {0x7c, 0x58, 0x3e, 0x03, 0x08, 0x7e, 0x01, 0x3d,
					0xc4, 0x44, 0xf2, 0x19, 0xfa, 0x69, 0xcf, 0xe4};
static const uint8_t command_proof[] = {0xc0, 0x90, 0xcf, 0xe4, 0xb5, 0xd6, 0x41, 0xb4,
					0xdd, 0x4f, 0x8d, 0x71, 0x0c, 0x7d, 0xad, 0x6d};
static zf_ble_auth_session_t session;

DEFINE_FFF_GLOBALS;
FAKE_VALUE_FUNC(bool, zf_control_ble_envelope, const uint8_t *, size_t);
FAKE_VALUE_FUNC(bool, zf_control_ble_busy);
FAKE_VALUE_FUNC(bool, zf_control_ble_proof_required, uint8_t);
FAKE_VALUE_FUNC(bool, fake_control_ble_execute, const uint8_t *, int64_t);

bool zf_control_ble_execute(const uint8_t request[ZF_BLE_CONTROL_SIZE], int64_t now_ms)
{
	return fake_control_ble_execute(request, now_ms);
}

static void reset_fakes(void)
{
	RESET_FAKE(zf_control_ble_envelope);
	RESET_FAKE(zf_control_ble_busy);
	RESET_FAKE(zf_control_ble_proof_required);
	RESET_FAKE(fake_control_ble_execute);
	FFF_RESET_HISTORY();
}

static void verify_control_calls(unsigned count)
{
	zassert_equal(count, fff.call_history_idx);
	zassert_equal(count >= 1, zf_control_ble_envelope_fake.call_count);
	zassert_equal(count >= 2, zf_control_ble_busy_fake.call_count);
	zassert_equal(count >= 3, zf_control_ble_proof_required_fake.call_count);
	zassert_equal(count >= 4, fake_control_ble_execute_fake.call_count);
	if (count >= 1) {
		zassert_equal((fff_function_t)zf_control_ble_envelope, fff.call_history[0]);
		zassert_equal_ptr(reboot_request, zf_control_ble_envelope_fake.arg0_val);
		zassert_equal(sizeof(reboot_request), zf_control_ble_envelope_fake.arg1_val);
	}
	if (count >= 2) {
		zassert_equal((fff_function_t)zf_control_ble_busy, fff.call_history[1]);
	}
	if (count >= 3) {
		zassert_equal((fff_function_t)zf_control_ble_proof_required, fff.call_history[2]);
		zassert_equal(reboot_request[2], zf_control_ble_proof_required_fake.arg0_val);
	}
	if (count >= 4) {
		zassert_equal((fff_function_t)fake_control_ble_execute, fff.call_history[3]);
		zassert_equal_ptr(reboot_request, fake_control_ble_execute_fake.arg0_val);
		zassert_equal(0, fake_control_ble_execute_fake.arg1_val);
	}
	reset_fakes();
}

static void before(void *fixture)
{
	(void)fixture;
	reset_fakes();
	for (unsigned i = 0; i < sizeof(key); ++i) {
		key[i] = (uint8_t)i;
	}
	for (unsigned i = 0; i < sizeof(nonce); ++i) {
		nonce[i] = (uint8_t)i;
	}
	for (unsigned i = 0; i < sizeof(uid); ++i) {
		uid[i] = (uint8_t)i;
	}
	zf_ble_auth_init(key, uid);
	zf_ble_auth_session_reset(&session);
}

static void after(void *fixture)
{
	(void)fixture;
	zassert_equal(0, fff.call_history_idx);
}

static void unlock(void)
{
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(0, zf_ble_auth_write_proof(&session, session_proof, 16, 0));
	zassert_true(session.unlocked);
}

ZTEST(ble_auth, test_worked_vector_proofs)
{
	uint8_t proof[ZF_BLE_AUTH_PROOF_SIZE];

	zf_ble_auth_proof(key, nonce, uid, (const uint8_t *)"SESSION01", 9, proof);
	zassert_mem_equal(session_proof, proof, 16);
	zf_ble_auth_proof(key, nonce, uid, reboot_request, sizeof(reboot_request), proof);
	zassert_mem_equal(command_proof, proof, 16);
}

ZTEST(ble_auth, test_session_unlock_then_command_proof_is_one_use)
{
	unlock();
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(0, zf_ble_auth_write_proof(&session, command_proof, 16, 10));
	zassert_equal(0, zf_ble_auth_authorize(&session, reboot_request, sizeof(reboot_request), 10));
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE,
				zf_ble_auth_authorize(&session, reboot_request, sizeof(reboot_request), 11));
}

ZTEST(ble_auth, test_proof_write_checks_length_delay_and_challenge_in_order)
{
	uint8_t bad[16] = {0};

	zassert_equal(ZF_ATT_ERR_INVALID_LENGTH, zf_ble_auth_write_proof(&session, bad, 15, 0));
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE, zf_ble_auth_write_proof(&session, bad, 16, 0));
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_write_proof(&session, bad, 16, 100));
	zassert_false(session.unlocked);
	zassert_equal(ZF_ATT_ERR_INVALID_LENGTH, zf_ble_auth_write_proof(&session, bad, 3, 200));
	zassert_equal(ZF_ATT_ERR_RATE_LIMITED, zf_ble_auth_write_proof(&session, bad, 16, 2099));
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE, zf_ble_auth_write_proof(&session, bad, 16, 2100));
}

ZTEST(ble_auth, test_retry_delay_is_global_across_sessions)
{
	zf_ble_auth_session_t other;
	uint8_t bad[16] = {0};

	zf_ble_auth_session_reset(&other);
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_write_proof(&session, bad, 16, 0));
	zf_ble_auth_set_nonce(&other, nonce);
	zassert_equal(ZF_ATT_ERR_RATE_LIMITED, zf_ble_auth_write_proof(&other, session_proof, 16, 1999));
	zassert_equal(0, zf_ble_auth_write_proof(&other, session_proof, 16, 2000));
}

ZTEST(ble_auth, test_authorize_order_locked_missing_proof_and_bad_mac)
{
	uint8_t bad[16] = {0};

	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_authorize(&session, reboot_request, 9, 0));
	unlock();
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE, zf_ble_auth_authorize(&session, reboot_request, 9, 0));
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_authorize(&session, reboot_request, 9, 0));
	zassert_true(session.nonce_valid);
	zassert_equal(0, zf_ble_auth_write_proof(&session, bad, 16, 0));
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_authorize(&session, reboot_request, 9, 0));
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_RATE_LIMITED, zf_ble_auth_write_proof(&session, command_proof, 16, 1));
}

ZTEST(ble_auth, test_new_nonce_invalidates_staged_proof)
{
	unlock();
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(0, zf_ble_auth_write_proof(&session, command_proof, 16, 0));
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_authorize(&session, reboot_request, 9, 0));
}

ZTEST(ble_auth, test_missing_key_is_unavailable)
{
	zf_ble_auth_init(NULL, uid);
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE, zf_ble_auth_write_proof(&session, session_proof, 16, 0));
}

ZTEST(ble_auth, test_control_write_refusals_before_proof_leave_the_staged_proof_usable)
{
	zassert_equal(ZF_ATT_ERR_REJECTED, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(0);
	unlock();
	zf_ble_auth_set_nonce(&session, nonce);
	zassert_equal(0, zf_ble_auth_write_proof(&session, command_proof, 16, 0));

	zassert_equal(ZF_ATT_ERR_ENVELOPE, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(1);
	zf_control_ble_envelope_fake.return_val = true;
	zf_control_ble_busy_fake.return_val = true;
	zassert_equal(ZF_ATT_ERR_UNLIKELY, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(2);

	zf_control_ble_envelope_fake.return_val = true;
	zf_control_ble_proof_required_fake.return_val = true;
	fake_control_ble_execute_fake.return_val = true;
	zassert_equal(0, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(4);
}

ZTEST(ble_auth, test_control_write_skips_proof_only_for_exempt_opcodes_and_reports_refused_execution)
{
	unlock();
	zf_control_ble_envelope_fake.return_val = true;
	zf_control_ble_proof_required_fake.return_val = true;
	zassert_equal(ZF_ATT_ERR_UNAVAILABLE, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(3);

	zf_control_ble_envelope_fake.return_val = true;
	zassert_equal(ZF_ATT_ERR_UNLIKELY, zf_ble_auth_control_write(&session, reboot_request, 9, 0));
	verify_control_calls(4);
}

ZTEST_SUITE(ble_auth, NULL, NULL, before, after, NULL);
