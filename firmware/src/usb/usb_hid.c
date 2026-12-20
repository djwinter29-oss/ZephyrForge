/*
 * Vendor HID management interface on the native USB OTG port.
 */
#include "usb/usb_device.h"
#include "usb/usb_internal.h"
#include <zephyr/sys/util.h>
#include "management/control.h"
#include "protocol/report_codec.h"
#include "management/report_builder.h"
#include "app/runtime.h"
#include "storage/storage.h"
#include "usb/usb_msc.h"

#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/usb/class/usbd_hid.h>

LOG_MODULE_REGISTER(zf_usb, LOG_LEVEL_INF);

#define TELEMETRY_PERIOD_MS 250
#define STORAGE_PERIOD_MS 500
#define REPORT_KEEPALIVE_MS 1000
#define REPORT_COMPLETION_TIMEOUT_MS 1000
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
#define USB_INPUT_REPORT_SIZE MAX(ZF_STORAGE_SIZE, MAX(ZF_TELEMETRY_SIZE, ZF_BENCHMARK_SIZE))
#else
#define USB_INPUT_REPORT_SIZE MAX(ZF_STORAGE_SIZE, ZF_TELEMETRY_SIZE)
#endif

#define FEATURE(id, size) 0x85, (id), 0x95, (size), 0x09, (id), 0xB1, 0x02
#define INPUT(id, size) 0x85, (id), 0x95, (size), 0x09, (id), 0x81, 0x02

#if defined(CONFIG_ZF_USB_PUBLICATION_TEST)
extern int64_t zf_usb_test_uptime_get(void);
extern int zf_usb_test_submit_report(uint16_t len, const uint8_t *report);
#define usb_uptime_get() zf_usb_test_uptime_get()
#define usb_submit_report(len, report) zf_usb_test_submit_report((len), (report))
#else
static const struct device *registered_hid;
#define usb_uptime_get() k_uptime_get()
#define usb_submit_report(len, report) hid_device_submit_report(registered_hid, (len), (report))
#endif

static const uint8_t report_descriptor[] = {
	0x06, 0x00, 0xFF,
	0x09, 0x01,
	0xA1, 0x01,
	0x15, 0x00,
	0x26, 0xFF, 0x00,
	0x75, 0x08,
	FEATURE(ZF_REPORT_IDENTITY, ZF_IDENTITY_SIZE),
	FEATURE(ZF_REPORT_CONFIG, ZF_CONFIG_SIZE),
	FEATURE(ZF_REPORT_MEMORY, ZF_MEMORY_SIZE),
	INPUT(ZF_REPORT_TELEMETRY, ZF_TELEMETRY_SIZE),
	INPUT(ZF_REPORT_STORAGE, ZF_STORAGE_SIZE),
#if IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK)
	INPUT(ZF_REPORT_BENCHMARK, ZF_BENCHMARK_SIZE),
#endif
	FEATURE(ZF_REPORT_CONTROL, ZF_CONTROL_SIZE),
	FEATURE(ZF_REPORT_WIRELESS, ZF_WIRELESS_SIZE),
	0xC0,
};

static atomic_t ready;
static atomic_t in_flight;
static atomic_t completion_stuck;
static atomic_t submission_failures;
static atomic_t cache_reset_pending;
static uint8_t input[1 + USB_INPUT_REPORT_SIZE] __aligned(4);
static int64_t in_flight_since;
static uint8_t telemetry_sequence;
static uint8_t storage_sequence;
static uint8_t benchmark_sequence;
static uint8_t last_storage[ZF_STORAGE_SIZE];
static uint8_t last_benchmark[ZF_BENCHMARK_SIZE];
static bool storage_cache_valid;
static bool benchmark_cache_valid;
static int64_t telemetry_attempt_at;
static int64_t storage_check_at;
static int64_t benchmark_check_at;
static int64_t storage_sent_at;
static int64_t benchmark_sent_at;
static void iface_ready(const struct device *dev, const bool is_ready)
{
	ARG_UNUSED(dev);
	atomic_set(&ready, is_ready);
	if (is_ready) {
		atomic_set(&cache_reset_pending, 1);
	} else {
		atomic_clear(&in_flight);
		atomic_clear(&completion_stuck);
	}
	zf_app_wakeup();
	LOG_INF("HID interface %s", is_ready ? "ready" : "not ready");
}

static int get_report(const struct device *dev, const uint8_t type, const uint8_t id, const uint16_t len,
		      uint8_t *const buf)
{
	uint16_t size = zf_management_report_size(id);
	zf_management_report_type_t report_type = zf_management_report_type(id);

	ARG_UNUSED(dev);
	bool valid_type = (type == HID_REPORT_TYPE_FEATURE && report_type == ZF_MANAGEMENT_REPORT_FEATURE) ||
			  (type == HID_REPORT_TYPE_INPUT && report_type == ZF_MANAGEMENT_REPORT_INPUT);

	if (!valid_type || size == 0 || len < size + 1) {
		return -ENOTSUP;
	}

	buf[0] = id;
	if (id == ZF_REPORT_CONTROL) {
		zf_app_lock();
		zf_control_usb_get(buf + 1);
		zf_app_unlock();
		/* Reading the correlated result shortens a pending storage ownership handoff. */
		zf_storage_result_read(buf[2]);
	} else if (zf_management_report_build(id, 0, buf + 1) != size) {
		return -ENOTSUP;
	}
	return size + 1;
}

static int set_report(const struct device *dev, const uint8_t type, const uint8_t id, const uint16_t len,
		      const uint8_t *const buf)
{
	bool accepted;

	ARG_UNUSED(dev);
	if (type != HID_REPORT_TYPE_FEATURE || id != ZF_REPORT_CONTROL || len != ZF_CONTROL_SIZE + 1 ||
	    buf[0] != ZF_REPORT_CONTROL) {
		return -ENOTSUP;
	}
	zf_app_lock();
	accepted = zf_control_usb_set(buf + 1, ZF_CONTROL_SIZE, usb_uptime_get());
	zf_app_unlock();
	/* A rejected envelope stalls the status stage and leaves the previous result readable. */
	return accepted ? 0 : -EINVAL;
}

static void input_report_done(const struct device *dev, const uint8_t *const report)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(report);
	atomic_clear(&in_flight);
	atomic_clear(&completion_stuck);
	zf_app_wakeup();
}

#if !defined(CONFIG_ZF_USB_PUBLICATION_TEST)
static const struct hid_device_ops hid_ops = {
	.iface_ready = iface_ready,
	.get_report = get_report,
	.set_report = set_report,
	.input_report_done = input_report_done,
};
#endif

#if !defined(CONFIG_ZF_USB_PUBLICATION_TEST)
int zf_usb_hid_register(const struct device *hid)
{
	registered_hid = hid;
	return hid_device_register(hid, report_descriptor, sizeof(report_descriptor), &hid_ops);
}
#endif

static bool submit(uint8_t id)
{
	uint8_t *sequence;
	uint8_t *cache = NULL;
	bool *cache_valid = NULL;
	int64_t *sent_at = NULL;
	uint8_t next_sequence;
	bool tracked = false;
	uint16_t size;
	int err;

	if (!atomic_cas(&in_flight, 0, 1)) {
		return false;
	}
	input[0] = id;
	if (id == ZF_REPORT_TELEMETRY) {
		sequence = &telemetry_sequence;
		size = ZF_TELEMETRY_SIZE;
	} else if (id == ZF_REPORT_STORAGE) {
		sequence = &storage_sequence;
		cache = last_storage;
		cache_valid = &storage_cache_valid;
		sent_at = &storage_sent_at;
		tracked = true;
		size = ZF_STORAGE_SIZE;
	} else {
		sequence = &benchmark_sequence;
		cache = last_benchmark;
		cache_valid = &benchmark_cache_valid;
		sent_at = &benchmark_sent_at;
		tracked = true;
		size = ZF_BENCHMARK_SIZE;
	}
	next_sequence = (uint8_t)(*sequence + 1u);
	(void)zf_management_report_build(id, next_sequence, input + 1);
	/* Ignore the fixed version and changing sequence when comparing retained snapshots. */
	if (tracked && *cache_valid && memcmp(input + 3, cache + 2, size - 2) == 0 &&
	    usb_uptime_get() - *sent_at < REPORT_KEEPALIVE_MS) {
		atomic_clear(&in_flight);
		return false;
	}
	err = usb_submit_report(size + 1, input);
	if (err != 0) {
		atomic_inc(&submission_failures);
		atomic_clear(&in_flight);
		return false;
	}
	in_flight_since = usb_uptime_get();
	atomic_clear(&completion_stuck);
	*sequence = next_sequence;
	if (tracked) {
		memcpy(cache, input + 1, size);
		*cache_valid = true;
		*sent_at = usb_uptime_get();
	}
	return true;
}

void zf_usb_device_poll(void)
{
	int64_t now = usb_uptime_get();

	zf_usb_msc_poll();
	if (!atomic_get(&ready)) {
		return;
	}
	if (atomic_get(&in_flight)) {
		if (!atomic_get(&completion_stuck) && now - in_flight_since >= REPORT_COMPLETION_TIMEOUT_MS &&
		    atomic_cas(&completion_stuck, 0, 1)) {
			if (atomic_get(&in_flight)) {
				LOG_ERR("HID report completion overdue; input buffer remains reserved");
			} else {
				atomic_clear(&completion_stuck);
			}
		}
		return;
	}
	if (atomic_cas(&cache_reset_pending, 1, 0)) {
		storage_cache_valid = false;
		benchmark_cache_valid = false;
		storage_check_at = 0;
		benchmark_check_at = 0;
	}
	if (now - telemetry_attempt_at >= TELEMETRY_PERIOD_MS) {
		telemetry_attempt_at = now;
		(void)submit(ZF_REPORT_TELEMETRY);
	} else if (IS_ENABLED(CONFIG_ZF_STORAGE) && now - storage_check_at >= STORAGE_PERIOD_MS) {
		storage_check_at = now;
		(void)submit(ZF_REPORT_STORAGE);
	} else if (IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) && now - benchmark_check_at >= STORAGE_PERIOD_MS) {
		benchmark_check_at = now;
		(void)submit(ZF_REPORT_BENCHMARK);
	}
}

int64_t zf_usb_device_next_deadline(void)
{
	if (!atomic_get(&ready)) {
		return INT64_MAX;
	}
	if (atomic_get(&in_flight)) {
		return atomic_get(&completion_stuck) ? INT64_MAX : in_flight_since + REPORT_COMPLETION_TIMEOUT_MS;
	}
	int64_t deadline = telemetry_attempt_at + TELEMETRY_PERIOD_MS;

	if (IS_ENABLED(CONFIG_ZF_STORAGE) && storage_check_at + STORAGE_PERIOD_MS < deadline) {
		deadline = storage_check_at + STORAGE_PERIOD_MS;
	}
	if (IS_ENABLED(CONFIG_ZF_STORAGE_BENCHMARK) && benchmark_check_at + STORAGE_PERIOD_MS < deadline) {
		deadline = benchmark_check_at + STORAGE_PERIOD_MS;
	}
	return deadline;
}

bool zf_usb_device_submission_stuck(void)
{
	return atomic_get(&completion_stuck) != 0;
}

uint32_t zf_usb_device_submission_failures(void)
{
	return (uint32_t)atomic_get(&submission_failures);
}

bool zf_usb_device_configured(void)
{
	return atomic_get(&ready) != 0;
}

#if defined(CONFIG_ZF_USB_PUBLICATION_TEST)
extern void zf_usb_test_set_ready(bool is_ready);
extern void zf_usb_test_report_done(void);
extern void zf_usb_test_reset_state(void);
extern void zf_usb_test_seed_sequences(uint8_t telemetry, uint8_t storage, uint8_t benchmark);
extern int zf_usb_test_get_report(uint8_t type, uint8_t id, uint16_t len, uint8_t *buf);
extern int zf_usb_test_set_report(uint8_t type, uint8_t id, uint16_t len, const uint8_t *buf);

void zf_usb_test_set_ready(bool is_ready)
{
	iface_ready(NULL, is_ready);
}

void zf_usb_test_report_done(void)
{
	input_report_done(NULL, NULL);
}

void zf_usb_test_reset_state(void)
{
	atomic_clear(&ready);
	atomic_clear(&in_flight);
	atomic_clear(&cache_reset_pending);
	telemetry_sequence = 0;
	storage_sequence = 0;
	benchmark_sequence = 0;
	in_flight_since = 0;
	atomic_clear(&completion_stuck);
	atomic_set(&submission_failures, 0);
	memset(last_storage, 0, sizeof(last_storage));
	memset(last_benchmark, 0, sizeof(last_benchmark));
	storage_cache_valid = false;
	benchmark_cache_valid = false;
	telemetry_attempt_at = 0;
	storage_check_at = 0;
	benchmark_check_at = 0;
	storage_sent_at = 0;
	benchmark_sent_at = 0;
}

void zf_usb_test_seed_sequences(uint8_t telemetry, uint8_t storage, uint8_t benchmark)
{
	telemetry_sequence = telemetry;
	storage_sequence = storage;
	benchmark_sequence = benchmark;
}

const uint8_t *zf_usb_test_report_descriptor(size_t *size)
{
	*size = sizeof(report_descriptor);
	return report_descriptor;
}

int zf_usb_test_get_report(uint8_t type, uint8_t id, uint16_t len, uint8_t *buf)
{
	return get_report(NULL, type, id, len, buf);
}

int zf_usb_test_set_report(uint8_t type, uint8_t id, uint16_t len, const uint8_t *buf)
{
	return set_report(NULL, type, id, len, buf);
}
#endif
