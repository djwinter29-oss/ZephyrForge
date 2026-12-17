#include <zephyr/ztest.h>
#include "management/credential_stage.h"

#include <string.h>

static zf_credential_stage_t stage;
static uint8_t args[64];
static const uint8_t saved_ssid[] = {'h', 'o', 'm', 'e'};
static zf_saved_network_t saved = {sizeof(saved_ssid), saved_ssid, "saved-password"};

static void before(void *fixture)
{
	(void)fixture;
	zf_credential_stage_reset(&stage);
	memset(args, 0, sizeof(args));
}

static const uint8_t *value(const char *text)
{
	memset(args, 0, sizeof(args));
	args[0] = (uint8_t)strlen(text);
	memcpy(args + 1, text, args[0]);
	return args;
}

ZTEST(credential_stage, test_argument_checks)
{
	memset(args, 'a', sizeof(args));
	args[0] = 33;
	zassert_equal(ZF_DETAIL_SSID_LENGTH, zf_credential_stage_check_ssid(args));
	args[0] = 32;
	zassert_equal(0, zf_credential_stage_check_ssid(args));
	zassert_equal(ZF_DETAIL_PASSWORD, zf_credential_stage_check_password(value("short")));
	zassert_equal(0, zf_credential_stage_check_password(value("")));
	zassert_equal(0, zf_credential_stage_check_password(value("password")));
	value("password");
	args[3] = 0x7F;
	zassert_equal(ZF_DETAIL_PASSWORD, zf_credential_stage_check_password(args));
	args[0] = 64;
	zassert_equal(ZF_DETAIL_KEY_LENGTH, zf_credential_stage_check_key(args));
	args[0] = 63;
	zassert_equal(0, zf_credential_stage_check_key(args));
	/* Control characters below the printable range are rejected as thoroughly as DEL. */
	value("password");
	args[3] = 0x1F;
	zassert_equal(ZF_DETAIL_PASSWORD, zf_credential_stage_check_password(args));
	/* The maximum staged password length is 63 printable bytes; one more is rejected. */
	memset(args, 'p', sizeof(args));
	args[0] = ZF_CREDENTIAL_STAGE_PASSWORD_MAX;
	zassert_equal(0, zf_credential_stage_check_password(args));
	args[0] = ZF_CREDENTIAL_STAGE_PASSWORD_MAX + 1;
	zassert_equal(ZF_DETAIL_PASSWORD, zf_credential_stage_check_password(args));
}

ZTEST(credential_stage, test_mark_tested_ignores_key_only_stage)
{
	uint8_t flags;
	uint8_t staged_state;

	zf_credential_stage_key(&stage, value(""), 0);
	zf_credential_stage_mark_tested(&stage, ZF_CREDENTIAL_STAGE_LIFETIME_MS);
	/* A key-only stage is not a network pair: it must not gain TESTED or a refreshed deadline. */
	zassert_false(stage.pair_tested);
	zf_credential_stage_encode(&stage, &flags, &staged_state);
	zassert_equal(ZF_CREDENTIAL_STAGE_FLAG_KEY, flags);
	zassert_equal(ZF_STAGED_EMPTY_KEY, staged_state);
	zassert_true(zf_credential_stage_tick(&stage, ZF_CREDENTIAL_STAGE_LIFETIME_MS + 1));
}

ZTEST(credential_stage, test_new_ssid_requires_password)
{
	zf_candidate_t candidate;

	zf_credential_stage_ssid(&stage, value("lab"), 0);
	zassert_equal(ZF_DETAIL_PAIR_INCOMPLETE, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal(ZF_DETAIL_PAIR_INCOMPLETE, zf_credential_stage_check_commit(&stage, &saved));
	zf_credential_stage_password(&stage, value("password"), 1);
	zassert_equal(0, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal(3, candidate.ssid_length);
	zassert_mem_equal("lab", candidate.ssid, 3);
	zassert_str_equal("password", candidate.password);
	zassert_equal(ZF_COMMIT_SSID | ZF_COMMIT_PASSWORD, zf_credential_stage_commit_mask(&stage));
}

ZTEST(credential_stage, test_password_only_uses_saved_ssid)
{
	zf_candidate_t candidate;

	zf_credential_stage_password(&stage, value("newpassword"), 0);
	zassert_equal(0, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal_ptr(saved_ssid, candidate.ssid);
	saved.ssid_length = 0;
	zassert_equal(ZF_DETAIL_PAIR_INCOMPLETE, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	saved.ssid_length = sizeof(saved_ssid);
}

ZTEST(credential_stage, test_same_ssid_keeps_saved_password)
{
	zf_candidate_t candidate;

	zf_credential_stage_ssid(&stage, value("home"), 0);
	zassert_equal(0, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_str_equal("saved-password", candidate.password);
}

ZTEST(credential_stage, test_empty_ssid_forgets_network_but_is_not_testable)
{
	zf_candidate_t candidate;
	uint8_t flags;
	uint8_t staged_state;

	zf_credential_stage_ssid(&stage, value(""), 0);
	zf_credential_stage_encode(&stage, &flags, &staged_state);
	zassert_equal(ZF_CREDENTIAL_STAGE_FLAG_SSID | ZF_CREDENTIAL_STAGE_FLAG_PASSWORD, flags);
	zassert_equal(ZF_STAGED_EMPTY_SSID | ZF_STAGED_EMPTY_PASSWORD, staged_state);
	zassert_equal(ZF_DETAIL_PAIR_INCOMPLETE, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal(0, zf_credential_stage_check_commit(&stage, &saved));
}

ZTEST(credential_stage, test_key_only_commit_and_clear_key)
{
	zf_candidate_t candidate;
	uint8_t flags;
	uint8_t staged_state;

	zf_credential_stage_key(&stage, value(""), 0);
	zassert_equal(0, stage.key_length);
	zassert_equal(ZF_DETAIL_NOTHING_STAGED, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal(0, zf_credential_stage_check_commit(&stage, &saved));
	zassert_equal(ZF_COMMIT_KEY, zf_credential_stage_commit_mask(&stage));
	zf_credential_stage_encode(&stage, &flags, &staged_state);
	zassert_equal(ZF_CREDENTIAL_STAGE_FLAG_KEY, flags);
	zassert_equal(ZF_STAGED_EMPTY_KEY, staged_state);
}

ZTEST(credential_stage, test_expiry_and_refresh)
{
	zf_candidate_t candidate;
	uint8_t flags;
	uint8_t staged_state;

	zassert_equal(ZF_DETAIL_NOTHING_STAGED, zf_credential_stage_check_commit(&stage, &saved));
	zf_credential_stage_password(&stage, value("password"), 0);
	zassert_false(zf_credential_stage_tick(&stage, ZF_CREDENTIAL_STAGE_LIFETIME_MS - 1));
	zf_credential_stage_mark_tested(&stage, 1000);
	zassert_false(zf_credential_stage_tick(&stage, ZF_CREDENTIAL_STAGE_LIFETIME_MS + 999));
	zf_credential_stage_encode(&stage, &flags, &staged_state);
	zassert_equal(ZF_CREDENTIAL_STAGE_FLAG_PASSWORD | ZF_CREDENTIAL_STAGE_FLAG_TESTED, flags);
	zassert_true(zf_credential_stage_tick(&stage, ZF_CREDENTIAL_STAGE_LIFETIME_MS + 1000));
	zassert_false(zf_credential_stage_active(&stage));
	zf_credential_stage_encode(&stage, &flags, &staged_state);
	zassert_equal(0, flags);
	zassert_equal(ZF_STAGED_EXPIRED, staged_state);
	zassert_equal(ZF_DETAIL_EXPIRED, zf_credential_stage_test_candidate(&stage, &saved, &candidate));
	zassert_equal(ZF_DETAIL_EXPIRED, zf_credential_stage_check_commit(&stage, &saved));
	zf_credential_stage_ssid(&stage, value("home"), 1);
	zassert_false(stage.expired);
}

ZTEST(credential_stage, test_restaging_clears_tested_flag)
{
	zf_credential_stage_password(&stage, value("password"), 0);
	zf_credential_stage_mark_tested(&stage, 0);
	zassert_true(stage.pair_tested);
	zf_credential_stage_key(&stage, value(""), 1);
	zassert_false(stage.pair_tested);
}

ZTEST_SUITE(credential_stage, NULL, NULL, before, NULL, NULL);
