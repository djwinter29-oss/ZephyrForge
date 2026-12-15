#include "management/report_builder.h"
#include "protocol/management_protocol.h"
#include "transport/usb_device.h"

#include <errno.h>
#include <string.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/ztest.h>

void zf_usb_test_set_ready(bool is_ready);
void zf_usb_test_report_done(void);
void zf_usb_test_reset_state(void);
void zf_usb_test_seed_sequences(uint8_t telemetry, uint8_t storage, uint8_t benchmark);
int64_t zf_usb_test_uptime_get(void);
int zf_usb_test_submit_report(uint16_t len, const uint8_t *report);
const uint8_t *zf_usb_test_report_descriptor(size_t *size);
int zf_usb_test_get_report(uint8_t type, uint8_t id, uint16_t len, uint8_t *buf);
int zf_usb_test_set_report(uint8_t type, uint8_t id, uint16_t len, const uint8_t *buf);

#define MAX_ATTEMPTS 128
#define MAX_REPORT_SIZE (1 + ZF_BENCHMARK_SIZE)

struct submission {
	uint8_t report[MAX_REPORT_SIZE];
	uint16_t len;
	int result;
};

static int64_t now_ms;
static uint8_t snapshots[ZF_REPORT_SETTINGS_HEALTH + 1][ZF_BENCHMARK_SIZE];
static struct submission attempts[MAX_ATTEMPTS];
static unsigned int attempt_count;
static uint8_t fail_report_id;
static unsigned int failures_remaining;
static bool control_set_accept;
static uint8_t control_set_payload[ZF_CONTROL_SIZE];
static unsigned int control_set_calls;

int64_t zf_usb_test_uptime_get(void)
{
	return now_ms;
}

int zf_usb_test_submit_report(uint16_t len, const uint8_t *report)
{
	zassert_true(attempt_count < ARRAY_SIZE(attempts), "submission log overflow");
	struct submission *attempt = &attempts[attempt_count++];

	attempt->len = len;
	memcpy(attempt->report, report, len);
	attempt->result = 0;
	if (report[0] == fail_report_id && failures_remaining > 0) {
		--failures_remaining;
		attempt->result = -EIO;
	}
	return attempt->result;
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
	case ZF_REPORT_SETTINGS_HEALTH:
		return ZF_SETTINGS_HEALTH_SIZE;
	case ZF_REPORT_TELEMETRY:
		return ZF_TELEMETRY_SIZE;
	case ZF_REPORT_STORAGE:
		return ZF_STORAGE_SIZE;
	case ZF_REPORT_BENCHMARK:
		return ZF_BENCHMARK_SIZE;
	case ZF_REPORT_CONTROL:
		return ZF_CONTROL_SIZE;
	default:
		return 0;
	}
}

zf_management_report_type_t zf_management_report_type(uint8_t id)
{
	switch (id) {
	case ZF_REPORT_IDENTITY:
	case ZF_REPORT_CONFIG:
	case ZF_REPORT_MEMORY:
	case ZF_REPORT_SETTINGS_HEALTH:
	case ZF_REPORT_WIRELESS:
	case ZF_REPORT_CONTROL:
		return ZF_MANAGEMENT_REPORT_FEATURE;
	case ZF_REPORT_TELEMETRY:
	case ZF_REPORT_STORAGE:
	case ZF_REPORT_BENCHMARK:
		return ZF_MANAGEMENT_REPORT_INPUT;
	default:
		return ZF_MANAGEMENT_REPORT_UNSUPPORTED;
	}
}

uint16_t zf_management_report_build(uint8_t id, uint8_t sequence, uint8_t *out)
{
	uint16_t size = zf_management_report_size(id);

	if (size == 0) {
		return 0;
	}
	memcpy(out, snapshots[id], size);
	out[0] = 1;
	if (id == ZF_REPORT_TELEMETRY || id == ZF_REPORT_STORAGE || id == ZF_REPORT_BENCHMARK) {
		out[1] = sequence;
	}
	return size;
}

void zf_app_lock(void) {}
void zf_app_unlock(void) {}
void zf_app_wakeup(void) {}
void zf_control_usb_get(uint8_t out[ZF_CONTROL_SIZE]) { memset(out, 0xA5, ZF_CONTROL_SIZE); }
bool zf_control_usb_set(const uint8_t *payload, size_t size, int64_t now) {
	ARG_UNUSED(now);
	++control_set_calls;
	if (size == ZF_CONTROL_SIZE) {
		memcpy(control_set_payload, payload, size);
	}
	return control_set_accept;
}
void zf_storage_result_read(uint8_t transaction) { ARG_UNUSED(transaction); }

static void reset_test_state(void *fixture)
{
	ARG_UNUSED(fixture);
	now_ms = 0;
	memset(snapshots, 0, sizeof(snapshots));
	memset(attempts, 0, sizeof(attempts));
	attempt_count = 0;
	fail_report_id = 0;
	failures_remaining = 0;
	control_set_accept = false;
	control_set_calls = 0;
	memset(control_set_payload, 0, sizeof(control_set_payload));
	zf_usb_test_reset_state();
}

static void drain_due_reports(void)
{
	for (unsigned int i = 0; i < 8; ++i) {
		unsigned int before = attempt_count;

		zf_usb_device_poll();
		if (attempt_count == before) {
			break;
		}
		if (attempts[before].result == 0) {
			zf_usb_test_report_done();
		}
	}
}

static unsigned int successful_submissions(uint8_t id)
{
	unsigned int count = 0;

	for (unsigned int i = 0; i < attempt_count; ++i) {
		if (attempts[i].report[0] == id && attempts[i].result == 0) {
			++count;
		}
	}
	return count;
}

static const struct submission *last_submission(uint8_t id, bool successful)
{
	for (unsigned int i = attempt_count; i > 0; --i) {
		const struct submission *attempt = &attempts[i - 1];

		if (attempt->report[0] == id && (successful ? attempt->result == 0 : attempt->result != 0)) {
			return attempt;
		}
	}
	return NULL;
}

#if IS_ENABLED(CONFIG_ZF_STORAGE)
ZTEST(usb_publication, test_snapshot_suppression_keepalive_and_change)
{
	zf_usb_test_set_ready(true);
	now_ms = 500;
	drain_due_reports();
	unsigned int storage_count = successful_submissions(ZF_REPORT_STORAGE);
	unsigned int benchmark_count = successful_submissions(ZF_REPORT_BENCHMARK);

	zassert_equal(storage_count, 1);
	zassert_equal(benchmark_count, 1);

	now_ms = 1000;
	drain_due_reports();
	zassert_equal(successful_submissions(ZF_REPORT_STORAGE), storage_count);
	zassert_equal(successful_submissions(ZF_REPORT_BENCHMARK), benchmark_count);

	now_ms = 1500;
	drain_due_reports();
	zassert_equal(successful_submissions(ZF_REPORT_STORAGE), storage_count + 1);
	zassert_equal(successful_submissions(ZF_REPORT_BENCHMARK), benchmark_count + 1);

	now_ms = 2000;
	drain_due_reports();
	zassert_equal(successful_submissions(ZF_REPORT_STORAGE), storage_count + 1);
	zassert_equal(successful_submissions(ZF_REPORT_BENCHMARK), benchmark_count + 1);

	snapshots[ZF_REPORT_STORAGE][2] = 1;
	snapshots[ZF_REPORT_BENCHMARK][2] = 1;
	now_ms = 2500;
	drain_due_reports();
	zassert_equal(successful_submissions(ZF_REPORT_STORAGE), storage_count + 2);
	zassert_equal(successful_submissions(ZF_REPORT_BENCHMARK), benchmark_count + 2);
}

ZTEST(usb_publication, test_failed_submit_retries_without_consuming_sequence)
{
	zf_usb_test_set_ready(true);
	now_ms = 500;
	drain_due_reports();
	const struct submission *prior = last_submission(ZF_REPORT_STORAGE, true);
	zassert_not_null(prior);
	uint8_t expected_sequence = (uint8_t)(prior->report[2] + 1u);

	snapshots[ZF_REPORT_STORAGE][2] = 1;
	fail_report_id = ZF_REPORT_STORAGE;
	failures_remaining = 1;
	now_ms = 1000;
	drain_due_reports();
	const struct submission *failed = last_submission(ZF_REPORT_STORAGE, false);
	zassert_not_null(failed);
	zassert_equal(failed->result, -EIO);
	zassert_equal(failed->report[2], expected_sequence);

	now_ms = 1500;
	drain_due_reports();
	const struct submission *retried = last_submission(ZF_REPORT_STORAGE, true);
	zassert_not_null(retried);
	zassert_equal(retried->report[2], expected_sequence);
}
#else
ZTEST(usb_publication, test_no_storage_report_is_readable_but_not_published)
{
	uint8_t report[ZF_STORAGE_SIZE + 1];
	size_t descriptor_size;
	const uint8_t *descriptor = zf_usb_test_report_descriptor(&descriptor_size);
	bool found_storage = false;

	for (size_t i = 0; i + 6 < descriptor_size; ++i) {
		if (descriptor[i] == 0x85 && descriptor[i + 1] == ZF_REPORT_STORAGE &&
		    descriptor[i + 2] == 0x95 && descriptor[i + 3] == ZF_STORAGE_SIZE &&
		    descriptor[i + 4] == 0x09 && descriptor[i + 5] == ZF_REPORT_STORAGE &&
		    descriptor[i + 6] == 0x81) {
			found_storage = true;
		}
	}
	zassert_true(found_storage);

	zf_usb_test_set_ready(true);
	for (now_ms = 250; now_ms <= 2500; now_ms += 250) {
		drain_due_reports();
	}
	zassert_true(successful_submissions(ZF_REPORT_TELEMETRY) > 0);
	zassert_equal(successful_submissions(ZF_REPORT_STORAGE), 0);
	zassert_equal(successful_submissions(ZF_REPORT_BENCHMARK), 0);
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_INPUT, ZF_REPORT_STORAGE, sizeof(report), report),
		      sizeof(report));
	zassert_equal(report[0], ZF_REPORT_STORAGE);
}
#endif

ZTEST(usb_publication, test_telemetry_failure_does_not_leave_overdue_deadline)
{
	zf_usb_test_set_ready(true);
	fail_report_id = ZF_REPORT_TELEMETRY;
	failures_remaining = 2;
	now_ms = 250;
	drain_due_reports();
	unsigned int after_first_failure = attempt_count;

	zassert_equal(attempts[0].result, -EIO);
	zassert_equal(attempts[0].report[2], 1);
	zassert_equal(zf_usb_device_submission_failures(), 1);
	zassert_true(zf_usb_device_next_deadline() > now_ms);
	zf_usb_device_poll();
	zassert_equal(attempt_count, after_first_failure);

	now_ms = 500;
	drain_due_reports();
	const struct submission *failed_again = last_submission(ZF_REPORT_TELEMETRY, false);
	zassert_not_null(failed_again);
	zassert_equal(failed_again->result, -EIO);
	zassert_equal(failed_again->report[2], attempts[0].report[2]);
	zassert_equal(zf_usb_device_submission_failures(), 2);
	zassert_true(zf_usb_device_next_deadline() > now_ms);
	unsigned int after_second_failure = attempt_count;
	zf_usb_device_poll();
	zassert_equal(attempt_count, after_second_failure);

	now_ms = 750;
	drain_due_reports();
	zassert_equal(successful_submissions(ZF_REPORT_TELEMETRY), 1);
	const struct submission *recovered = last_submission(ZF_REPORT_TELEMETRY, true);
	zassert_not_null(recovered);
	zassert_equal(recovered->report[2], attempts[0].report[2]);
	zassert_equal(zf_usb_device_submission_failures(), 2);
}

#if IS_ENABLED(CONFIG_ZF_STORAGE)
ZTEST(usb_publication, test_sequence_wrap_and_reconnect_cache_reset)
{
	zf_usb_test_seed_sequences(0, UINT8_MAX, UINT8_MAX);
	zf_usb_test_set_ready(true);
	now_ms = 500;
	drain_due_reports();
	const struct submission *storage = last_submission(ZF_REPORT_STORAGE, true);
	const struct submission *benchmark = last_submission(ZF_REPORT_BENCHMARK, true);
	zassert_not_null(storage);
	zassert_not_null(benchmark);
	zassert_equal(storage->report[2], 0);
	zassert_equal(benchmark->report[2], 0);

	zf_usb_test_set_ready(false);
	zf_usb_test_set_ready(true);
	now_ms = 750;
	drain_due_reports();
	storage = last_submission(ZF_REPORT_STORAGE, true);
	benchmark = last_submission(ZF_REPORT_BENCHMARK, true);
	zassert_not_null(storage);
	zassert_not_null(benchmark);
	zassert_equal(storage->report[2], 1);
	zassert_equal(benchmark->report[2], 1);
}
#endif

ZTEST(usb_publication, test_accepted_submission_timeout_does_not_reuse_buffer)
{
	zf_usb_test_set_ready(true);
	now_ms = 250;
	zf_usb_device_poll();
	zassert_equal(attempt_count, 1);
	zassert_equal(attempts[0].result, 0);
	zassert_false(zf_usb_device_submission_stuck());
	zassert_equal(zf_usb_device_next_deadline(), 1250);

	now_ms = 1250;
	zf_usb_device_poll();
	zassert_true(zf_usb_device_submission_stuck());
	zassert_equal(zf_usb_device_next_deadline(), INT64_MAX);
	unsigned int submissions_while_stuck = attempt_count;
	uint8_t held_report[MAX_REPORT_SIZE];
	memcpy(held_report, attempts[0].report, attempts[0].len);

	now_ms += 5000;
	zf_usb_device_poll();
	zassert_equal(attempt_count, submissions_while_stuck);
	zassert_mem_equal(attempts[0].report, held_report, attempts[0].len);

	zf_usb_test_report_done();
	zassert_false(zf_usb_device_submission_stuck());
	zf_usb_device_poll();
	zassert_true(attempt_count > submissions_while_stuck);
}

ZTEST(usb_publication, test_disconnect_releases_stuck_submission_but_ready_does_not)
{
	zf_usb_test_set_ready(true);
	now_ms = 250;
	zf_usb_device_poll();
	now_ms = 1250;
	zf_usb_device_poll();
	zassert_true(zf_usb_device_submission_stuck());

	zf_usb_test_set_ready(true);
	zassert_true(zf_usb_device_submission_stuck());
	zassert_equal(zf_usb_device_next_deadline(), INT64_MAX);
	zf_usb_test_set_ready(false);
	zassert_false(zf_usb_device_submission_stuck());
	zf_usb_test_set_ready(true);
	now_ms = 1500;
	zf_usb_device_poll();
	zassert_equal(attempt_count, 2);
}

ZTEST(usb_publication, test_descriptor_and_feature_callbacks_use_production_paths)
{
	size_t descriptor_size;
	const uint8_t *descriptor = zf_usb_test_report_descriptor(&descriptor_size);
	bool found_control_feature = false;
	bool found_health_feature = false;

	for (size_t i = 0; i + 6 < descriptor_size; ++i) {
		if (descriptor[i] == 0x85 && descriptor[i + 1] == ZF_REPORT_CONTROL &&
		    descriptor[i + 2] == 0x95 && descriptor[i + 3] == ZF_CONTROL_SIZE &&
		    descriptor[i + 4] == 0x09 && descriptor[i + 5] == ZF_REPORT_CONTROL &&
		    descriptor[i + 6] == 0xB1) {
			found_control_feature = true;
		}
		if (descriptor[i] == 0x85 && descriptor[i + 1] == ZF_REPORT_SETTINGS_HEALTH &&
		    descriptor[i + 2] == 0x95 && descriptor[i + 3] == ZF_SETTINGS_HEALTH_SIZE &&
		    descriptor[i + 4] == 0x09 && descriptor[i + 5] == ZF_REPORT_SETTINGS_HEALTH &&
		    descriptor[i + 6] == 0xB1) {
			found_health_feature = true;
		}
	}
	zassert_true(found_control_feature);
	zassert_true(found_health_feature);

	uint8_t input_report[ZF_CONTROL_SIZE + 1] = {0};
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_CONTROL,
					     sizeof(input_report), input_report),
		      sizeof(input_report));
	zassert_equal(input_report[0], ZF_REPORT_CONTROL);
	zassert_equal(input_report[1], 0xA5);
	uint8_t identity_report[ZF_IDENTITY_SIZE + 1];
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_IDENTITY,
					     sizeof(identity_report), identity_report),
		      sizeof(identity_report));
	zassert_equal(identity_report[0], ZF_REPORT_IDENTITY);
	zassert_equal(identity_report[1], 1);
	uint8_t health_report[ZF_SETTINGS_HEALTH_SIZE + 1];
	snapshots[ZF_REPORT_SETTINGS_HEALTH][1] = 3;
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_SETTINGS_HEALTH,
					     sizeof(health_report), health_report), sizeof(health_report));
	zassert_equal(health_report[0], ZF_REPORT_SETTINGS_HEALTH);
	zassert_equal(health_report[1], 1);
	zassert_equal(health_report[2], 3);
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_INPUT, ZF_REPORT_CONTROL,
					     sizeof(input_report), input_report),
		      -ENOTSUP);
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_TELEMETRY,
					     sizeof(input_report), input_report),
		      -ENOTSUP);
	zassert_equal(zf_usb_test_get_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_CONTROL,
					     sizeof(input_report) - 1, input_report),
		      -ENOTSUP);

	uint8_t output_report[ZF_CONTROL_SIZE + 1] = {ZF_REPORT_CONTROL};
	memset(output_report + 1, 0x5A, ZF_CONTROL_SIZE);
	control_set_accept = true;
	zassert_equal(zf_usb_test_set_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_CONTROL,
					     sizeof(output_report), output_report),
		      0);
	zassert_equal(control_set_calls, 1);
	zassert_mem_equal(control_set_payload, output_report + 1, ZF_CONTROL_SIZE);
	control_set_accept = false;
	zassert_equal(zf_usb_test_set_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_CONTROL,
					     sizeof(output_report), output_report),
		      -EINVAL);
	zassert_equal(control_set_calls, 2);
	zassert_equal(zf_usb_test_set_report(HID_REPORT_TYPE_FEATURE, ZF_REPORT_TELEMETRY,
					     sizeof(output_report), output_report),
		      -ENOTSUP);
}

ZTEST_SUITE(usb_publication, NULL, NULL, reset_test_state, NULL, NULL);
