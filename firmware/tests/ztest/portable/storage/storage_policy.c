#include <zephyr/ztest.h>
#include "storage/storage_policy.h"

#include <errno.h>
#include <string.h>

static zf_storage_t published;
static bool published_busy;
static int open_result;
static int close_result;
static int refresh_result;
static unsigned opens;
static unsigned closes;
static unsigned refreshes;
static unsigned transition_publishes;
static bool opened_usb;
static bool mount_failed;
static bool cleanup_pending;
static int64_t completed_at;

void zf_storage_service_publish(const zf_storage_t *storage, bool busy)
{
	published = *storage;
	published_busy = busy;
	if (storage->msc_transition_pending) {
		++transition_publishes;
	}
}

int zf_storage_media_open(bool usb, zf_storage_t *storage)
{
	zassert_true(published_busy);
	zassert_false(published.sample_valid);
	zassert_false(published.msc_enabled);
	++opens;
	opened_usb = usb;
	storage->initialized = open_result == 0;
	storage->block_count = storage->initialized ? 12345 : 0;
	storage->cid_valid = storage->initialized;
	memset(storage->cid, storage->initialized ? 0x1b : 0, sizeof(storage->cid));
	storage->bus_clock_hz = storage->initialized ? 25000000 : 0;
	storage->filesystem_format = storage->initialized && !usb && !mount_failed ? 3 : 0;
	if (usb) {
		zassert_true(published.msc_transition_pending);
		zassert_false(published.msc_enabled);
		++refreshes;
	}
	return open_result != 0 ? open_result : mount_failed && !usb ? -ENODEV : usb ? refresh_result : 0;
}

int64_t zf_storage_media_time(void)
{
	return completed_at;
}

int zf_storage_media_close(void)
{
	zassert_true(published_busy);
	zassert_false(published.msc_enabled);
	++closes;
	cleanup_pending = close_result != 0;
	return close_result;
}

bool zf_storage_media_cleanup_pending(void)
{
	return cleanup_pending;
}

static void before(void *fixture)
{
	(void)fixture;
	memset(&published, 0, sizeof(published));
	open_result = close_result = refresh_result = 0;
	opens = closes = refreshes = 0;
	transition_publishes = 0;
	opened_usb = false;
	mount_failed = false;
	cleanup_pending = false;
	completed_at = 0;
	zf_storage_policy_init(true, false, 0);
}

ZTEST_SUITE(storage_policy, NULL, NULL, before, NULL, NULL);

ZTEST(storage_policy, test_insertion_is_debounced_then_mounted_and_removal_clears_all_card_facts)
{
	zf_storage_policy_poll(2, 10, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(false, 60, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 100, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 199, ZF_STORAGE_NO_REQUEST);
	zassert_equal(0, opens);
	zf_storage_policy_poll(true, 200, ZF_STORAGE_NO_REQUEST);
	zassert_equal(1, opens);
	zassert_false(opened_usb);
	zassert_true(published.present);
	zassert_true(published.initialized);
	zassert_true(published.capacity_valid);
	zassert_equal(3, published.filesystem_format);
	zf_storage_policy_poll(false, 250, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(false, 350, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.present);
	zassert_false(published.initialized);
	zassert_equal(0, published.block_count);
	zassert_equal(0, published.filesystem_format);
	zassert_false(published.cid_valid);
	for (size_t i = 0; i < sizeof(published.cid); ++i) {
		zassert_equal(0, published.cid[i]);
	}
	zassert_equal(0, published.bus_clock_hz);
}

ZTEST(storage_policy, test_boot_mount_and_failed_mount_retry_are_paced)
{
	zf_storage_policy_init(true, true, 0);
	open_result = -EIO;
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zassert_equal(1, opens);
	zassert_true(published.present);
	zassert_false(published.initialized);
	zassert_equal(0, published.block_count);
	zf_storage_policy_poll(true, ZF_STORAGE_RETRY_MS - 1, ZF_STORAGE_NO_REQUEST);
	zassert_equal(1, opens);
	open_result = 0;
	zf_storage_policy_poll(true, ZF_STORAGE_RETRY_MS, ZF_STORAGE_NO_REQUEST);
	zassert_equal(2, opens);
	zassert_true(published.initialized);
}

ZTEST(storage_policy, test_usb_export_invalidates_sd_sample_and_replacement_does_not_reexport)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 1, 1);
	zassert_true(opened_usb);
	zassert_equal(1, refreshes);
	zassert_true(published.msc_enabled);
	zassert_false(published.sample_valid);
	zassert_false(published.msc_transition_pending);
	zf_storage_policy_poll(false, 10, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(false, 110, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.msc_enabled);
	zf_storage_policy_poll(true, 200, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 300, ZF_STORAGE_NO_REQUEST);
	zassert_false(opened_usb);
	zassert_false(published.msc_enabled);
	zassert_true(published.sample_valid);
}

ZTEST(storage_policy, test_confirmed_return_remounts_and_failed_handoff_does_not_claim_a_new_owner)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 1, 1);
	zf_storage_policy_poll(true, 2, 0);
	zassert_false(opened_usb);
	zassert_false(published.msc_enabled);
	zassert_true(published.initialized);
	refresh_result = -EIO;
	zf_storage_policy_poll(true, 3, 1);
	zassert_true(published.msc_request_rejected);
	zassert_false(published.msc_enabled);
	zassert_false(published.initialized);
	zassert_equal(0, published.block_count);
}

ZTEST(storage_policy, test_card_changed_before_an_admitted_request_cancels_it_without_media_io)
{
	zf_storage_policy_poll(false, 100, ZF_STORAGE_CANCEL_REQUEST);
	zassert_equal(0, opens);
	zassert_equal(0, refreshes);
	zassert_true(published.msc_request_rejected);
	zassert_false(published.msc_transition_pending);
}

ZTEST(storage_policy, test_detect_error_revokes_usb_and_recovery_remounts_only_after_debounce)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 1, 1);
	transition_publishes = 0;
	zf_storage_policy_poll(-EIO, 2, ZF_STORAGE_CANCEL_REQUEST);
	zassert_false(published.msc_enabled);
	zassert_false(published.msc_transition_pending);
	zassert_true(transition_publishes > 0);
	zassert_false(published.sample_valid);
	zassert_false(published_busy);
	zassert_false(published.presence_known);
	zassert_equal(0, published.block_count);
	zassert_true(published.msc_request_rejected);
	unsigned before = opens;

	zf_storage_policy_poll(true, 10, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.sample_valid);
	zassert_equal(before, opens);
	zf_storage_policy_poll(2, 110, ZF_STORAGE_NO_REQUEST);
	zassert_true(published.sample_valid);
	zassert_true(published.initialized);
	zassert_false(opened_usb);
	zassert_false(published.msc_enabled);
}

ZTEST(storage_policy, test_brief_removal_revokes_export_and_replacement_waits_for_stable_insertion)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 1, 1);
	unsigned before = opens;

	zf_storage_policy_poll(false, 10, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.msc_enabled);
	zassert_false(published.initialized);
	zassert_false(published.sample_valid);
	zf_storage_policy_poll(true, 20, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(true, 119, ZF_STORAGE_NO_REQUEST);
	zassert_equal(before, opens);
	zf_storage_policy_poll(true, 120, ZF_STORAGE_NO_REQUEST);
	zassert_equal(before + 1, opens);
	zassert_false(opened_usb);
	zassert_false(published.msc_enabled);
}

ZTEST(storage_policy, test_failed_mount_retains_hardware_identity_and_retries_from_completion)
{
	zf_storage_policy_init(true, true, 0);
	mount_failed = true;
	completed_at = 5000;
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zassert_true(published.sample_valid);
	zassert_true(published.initialized);
	zassert_true(published.capacity_valid);
	zassert_true(published.cid_valid);
	for (size_t i = 0; i < sizeof(published.cid); ++i) {
		zassert_equal(0x1b, published.cid[i]);
	}
	zassert_equal(12345, published.block_count);
	zassert_equal(25000000, published.bus_clock_hz);
	zassert_equal(0, published.filesystem_format);
	zf_storage_policy_poll(true, 6999, ZF_STORAGE_NO_REQUEST);
	zassert_equal(1, opens);
	mount_failed = false;
	zf_storage_policy_poll(true, 7000, ZF_STORAGE_NO_REQUEST);
	zassert_equal(2, opens);
	zassert_equal(3, published.filesystem_format);
}

ZTEST(storage_policy, test_unmounted_card_can_export_only_on_request_and_failed_export_clears_identity)
{
	zf_storage_policy_init(true, true, 0);
	mount_failed = true;
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.msc_enabled);
	zf_storage_policy_poll(true, 1, 1);
	zassert_true(published.msc_enabled);
	zf_storage_policy_poll(true, 2, 0);
	zassert_false(published.msc_enabled);
	zassert_true(published.initialized);
	zassert_true(published.msc_request_rejected);
	zassert_equal(0, published.filesystem_format);
	refresh_result = -EIO;
	zf_storage_policy_poll(true, 3, 1);
	zassert_false(published.initialized);
	zassert_false(published.cid_valid);
	for (size_t i = 0; i < sizeof(published.cid); ++i) {
		zassert_equal(0, published.cid[i]);
	}
	zassert_equal(0, published.bus_clock_hz);
}

ZTEST(storage_policy, test_detection_error_clears_unmounted_card_identity)
{
	zf_storage_policy_init(true, true, 0);
	mount_failed = true;
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	zf_storage_policy_poll(-EIO, 1, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.sample_valid);
	zassert_false(published.cid_valid);
	for (size_t i = 0; i < sizeof(published.cid); ++i) {
		zassert_equal(0, published.cid[i]);
	}
	zassert_equal(0, published.block_count);
}

ZTEST(storage_policy, test_unconfigured_policy_performs_no_media_io)
{
	zf_storage_policy_init(false, true, 0);
	zf_storage_policy_poll(true, 100, 1);
	zf_storage_policy_poll(true, 200, ZF_STORAGE_NO_REQUEST);
	zassert_equal(0, opens);
	zassert_equal(0, closes);
	zassert_equal(0, refreshes);
	zassert_false(published_busy);
	zassert_false(published.present);
}

ZTEST(storage_policy, test_export_request_without_a_card_is_rejected_without_media_io)
{
	zf_storage_policy_init(true, false, 0);
	zf_storage_policy_poll(false, 10, 1);
	zassert_equal(0, opens);
	zassert_true(published.msc_request_rejected);
	zassert_false(published.msc_transition_pending);
	zassert_false(published.msc_enabled);
}

ZTEST(storage_policy, test_export_open_failure_rejects_request_and_clears_identity)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	open_result = -EIO;
	zf_storage_policy_poll(true, 1, 1);
	zassert_true(published.msc_request_rejected);
	zassert_false(published.msc_enabled);
	zassert_false(published.initialized);
	zassert_false(published.cid_valid);
	zassert_equal(0, published.block_count);
}

ZTEST(storage_policy, test_cleanup_failure_remains_visible_until_close_succeeds)
{
	zf_storage_policy_init(true, true, 0);
	zf_storage_policy_poll(true, 0, ZF_STORAGE_NO_REQUEST);
	close_result = -EIO;
	zf_storage_policy_poll(false, 10, ZF_STORAGE_NO_REQUEST);
	zassert_true(published.cleanup_required);
	zassert_false(published.sample_valid);
	zf_storage_policy_poll(false, 110, ZF_STORAGE_NO_REQUEST);
	zassert_true(published.cleanup_required);
	close_result = 0;
	zf_storage_policy_poll(true, 210, ZF_STORAGE_NO_REQUEST);
	zassert_true(published.cleanup_required);
	zf_storage_policy_poll(true, 310, ZF_STORAGE_NO_REQUEST);
	zassert_false(published.cleanup_required);
	zassert_true(published.initialized);
}
