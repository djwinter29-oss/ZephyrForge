#include <zephyr/ztest.h>
#include "benchmark/benchmark_engine.h"

#include <errno.h>
#include <string.h>

static uint8_t file[1024u * 1024u];
static uint32_t position;
static uint32_t ticks;
static bool exists;
static bool corrupt;
static bool short_transfer;
static bool short_read;
static bool oversize;
static bool cancel;
static bool cancel_during_read;
static bool close_failure;
static bool removed;
static bool remove_during_write;
static bool unlink_failure;
static bool writing;
static unsigned opens;
static unsigned deletes;
static zf_benchmark_t last;
#define CHUNKS ((sizeof(file) + ZF_BENCHMARK_CHUNK_SIZE - 1u) / ZF_BENCHMARK_CHUNK_SIZE)
#define CLOSE_MS 100u

static void before(void *fixture)
{
	(void)fixture;
	position = ticks = opens = deletes = 0;
	exists = corrupt = short_transfer = short_read = oversize = cancel = close_failure = removed = false;
	cancel_during_read = writing = remove_during_write = unlink_failure = false;
	memset(&last, 0, sizeof(last));
}

ZTEST_SUITE(benchmark_engine, NULL, NULL, before, NULL, NULL);

#ifdef ZF_BENCHMARK_HEAP_BUFFER
ZTEST(benchmark_engine, test_unavailable_buffer_fails_before_creating_a_file)
{
	void *reserve = k_malloc(60u * 1024u);

	zassert_not_null(reserve);
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_IO, last.error);
	zassert_equal(0, opens);
	zassert_equal(0, deletes);
	zassert_false(exists);
	k_free(reserve);

	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_PASSED, last.state);
	reserve = k_malloc(60u * 1024u);
	zassert_not_null(reserve);
	k_free(reserve);
}
#endif

int zf_benchmark_media_preflight(uint32_t size_mib)
{
	zassert_equal(1, size_mib);
	return exists ? ZF_BENCHMARK_ERROR_EXISTS : 0;
}

int zf_benchmark_media_open(bool write)
{
	++opens;
	writing = write;
	position = 0;
	if (write) {
		if (exists) {
			return -EEXIST;
		}
		exists = true;
	}
	return 0;
}

int zf_benchmark_media_transfer(bool write, uint8_t *data, uint32_t size, uint32_t *count)
{
	zassert_equal(0, (uintptr_t)data % ZF_BENCHMARK_BUFFER_ALIGNMENT);
	zassert_equal(0, (uintptr_t)data % _Alignof(uint32_t));
#ifdef ZF_BENCHMARK_HEAP_BUFFER
	zassert_equal(0, (uintptr_t)data % sizeof(void *));
#endif
	ticks += 5;
	if (removed) {
		*count = 0;
		return -ENOMEDIUM;
	}
	if (oversize && write) {
		/* A driver reporting more bytes than requested must not be trusted or counted. */
		*count = size + 16u;
		return 0;
	}
	*count = (short_transfer || (short_read && !write)) ? size / 2 : size;
	zassert_true(position + *count <= sizeof(file));
	if (write) {
		memcpy(file + position, data, *count);
	} else {
		memcpy(data, file + position, *count);
		if (corrupt) {
			data[7] ^= 0x80;
		}
	}
	position += *count;
	return 0;
}

int zf_benchmark_media_close(void)
{
	ticks += CLOSE_MS;
	return removed ? -ENOMEDIUM : close_failure ? -EIO : 0;
}

int zf_benchmark_media_remove(void)
{
	++deletes;
	zassert_true(exists);
	if (unlink_failure) {
		return -EIO;
	}
	exists = false;
	return 0;
}

uint32_t zf_benchmark_media_time(void)
{
	return ticks;
}

bool zf_benchmark_service_publish(const zf_benchmark_t *status)
{
	zassert_true(status->written_bytes <= status->target_bytes);
	zassert_true(status->read_bytes <= status->written_bytes);
	zassert_true(status->mismatch_count <= status->read_bytes);
	last = *status;
	if (remove_during_write && position >= ZF_BENCHMARK_CHUNK_SIZE) {
		removed = true;
	}
	if (cancel_during_read && !writing && position >= ZF_BENCHMARK_CHUNK_SIZE &&
	    status->state == ZF_BENCHMARK_READING) {
		return false;
	}
	return !(cancel && writing && position >= ZF_BENCHMARK_CHUNK_SIZE);
}

ZTEST(benchmark_engine, test_benchmark_writes_verifies_and_removes_only_its_own_file)
{
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_PASSED, last.state);
	zassert_equal(sizeof(file), last.target_bytes);
	zassert_equal(sizeof(file), last.written_bytes);
	zassert_equal(sizeof(file), last.read_bytes);
	zassert_equal(0, last.mismatch_count);
	zassert_equal(5u * CHUNKS + CLOSE_MS, last.write_elapsed_ms);
	zassert_equal(5u * CHUNKS + CLOSE_MS, last.read_elapsed_ms);
	zassert_equal(2, opens);
	zassert_equal(1, deletes);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_existing_file_is_neither_opened_nor_deleted)
{
	exists = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_EXISTS, last.error);
	zassert_equal(0, opens);
	zassert_equal(0, deletes);
	zassert_true(exists);
}

ZTEST(benchmark_engine, test_short_write_is_not_replayed_and_cleanup_is_attempted)
{
	short_transfer = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_IO, last.error);
	zassert_equal(ZF_BENCHMARK_CHUNK_SIZE / 2, last.written_bytes);
	zassert_equal(0, last.read_bytes);
	zassert_equal(5u + CLOSE_MS, last.write_elapsed_ms);
	zassert_equal(1, opens);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_corruption_counts_differing_bytes_and_fails_verification)
{
	corrupt = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_VERIFY, last.error);
	zassert_equal(1, last.mismatch_count);
	zassert_equal(ZF_BENCHMARK_CHUNK_SIZE, last.read_bytes);
	zassert_equal(5u + CLOSE_MS, last.read_elapsed_ms);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_cancellation_retains_partial_counts_and_removes_the_created_file)
{
	cancel = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_CANCELLED, last.state);
	zassert_equal(ZF_BENCHMARK_CHUNK_SIZE, last.written_bytes);
	zassert_equal(0, last.read_bytes);
	zassert_equal(5u + CLOSE_MS, last.write_elapsed_ms);
	zassert_equal(0, last.read_elapsed_ms);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_close_failure_does_not_unlink_a_still_open_file)
{
	close_failure = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_IO, last.error);
	zassert_equal(ZF_BENCHMARK_FILE_REMAINS, last.flags);
	zassert_equal(0, deletes);
	zassert_true(exists);
}

ZTEST(benchmark_engine, test_removal_stops_io_without_reopening_or_unlinking_replacement_media)
{
	remove_during_write = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_CARD, last.error);
	zassert_equal(ZF_BENCHMARK_CHUNK_SIZE, last.written_bytes);
	zassert_equal(1, opens);
	zassert_equal(0, deletes);
	zassert_true(last.flags & ZF_BENCHMARK_FILE_REMAINS);
}

ZTEST(benchmark_engine, test_cleanup_failure_is_not_reported_as_passed)
{
	unlink_failure = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_CLEANUP, last.error);
	zassert_equal(sizeof(file), last.read_bytes);
	zassert_true(last.flags & ZF_BENCHMARK_FILE_REMAINS);
}

ZTEST(benchmark_engine, test_size_guard_rejects_zero_and_oversize_without_platform_io)
{
	zf_benchmark_engine_run(0);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_SIZE, last.error);
	zassert_equal(0, last.target_bytes);
	zassert_equal(0, opens);
	zassert_equal(0, deletes);
	zassert_false(exists);

	zf_benchmark_engine_run(ZF_BENCHMARK_MAX_MIB + 1u);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_SIZE, last.error);
	zassert_equal(0, last.target_bytes);
	zassert_equal(0, opens);
	zassert_equal(0, deletes);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_oversize_transfer_report_is_not_trusted)
{
	oversize = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_IO, last.error);
	zassert_equal(0, last.written_bytes);
	zassert_equal(0, last.read_bytes);
	zassert_equal(1, opens);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_short_read_fails_io_without_reaching_verification)
{
	short_read = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_FAILED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_IO, last.error);
	zassert_equal(0, last.read_bytes);
	zassert_equal(sizeof(file), last.written_bytes);
	zassert_equal(2, opens);
	zassert_equal(1, deletes);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_cancellation_during_read_stops_before_completing_verification)
{
	cancel_during_read = true;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_CANCELLED, last.state);
	zassert_equal(ZF_BENCHMARK_ERROR_NONE, last.error);
	zassert_equal(sizeof(file), last.written_bytes);
	zassert_equal(ZF_BENCHMARK_CHUNK_SIZE, last.read_bytes);
	zassert_equal(5u + CLOSE_MS, last.read_elapsed_ms);
	zassert_equal(2, opens);
	zassert_equal(1, deletes);
	zassert_false(exists);
}

ZTEST(benchmark_engine, test_phase_timing_survives_millisecond_counter_wrap)
{
	ticks = UINT32_MAX - 2u;
	zf_benchmark_engine_run(1);
	zassert_equal(ZF_BENCHMARK_PASSED, last.state);
	zassert_equal(5u * CHUNKS + CLOSE_MS, last.write_elapsed_ms);
	zassert_equal(5u * CHUNKS + CLOSE_MS, last.read_elapsed_ms);
}
