/**
 * @file flash.h
 * @brief Partition-relative flash reads and verified single-page writes.
 */
#ifndef ZEPHYRFORGE_FLASH_H
#define ZEPHYRFORGE_FLASH_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/** Completion of a queued flash write, with zero or a negative errno. */
typedef void (*zf_flash_done_t)(int err);

/**
 * @brief Read from a flash partition.
 * @param partition Zephyr flash-map partition ID.
 * @param offset Partition-relative byte offset.
 * @param data Destination buffer.
 * @param size Number of bytes to read.
 * @return 0 on success, otherwise a negative errno.
 */
int zf_flash_read(uint8_t partition, off_t offset, void *data, size_t size);

/**
 * @brief Erase one page, write data at its start and verify it by readback.
 *
 * The offset must identify a page boundary inside the partition and the entire erase page and data must fit
 * inside that partition. The remainder of the page is erased; existing data there is not preserved.
 * Callers must coordinate access to the affected page with other flash users.
 * The underlying driver may impose additional write alignment requirements.
 * @param partition Zephyr flash-map partition ID.
 * @param offset Partition-relative page offset.
 * @param data Bytes to write.
 * @param size Number of bytes to write, at most one page.
 * @return 0 on success, otherwise a negative errno.
 */
int zf_flash_write_verified(uint8_t partition, off_t offset, const void *data, size_t size);

/**
 * @brief Queue a verified single-page write on the dedicated flash work queue.
 *
 * Only one queued or running write is admitted at a time; concurrent submissions return -EBUSY.
 * The caller must keep data unchanged and available until completion. Partition and page validation errors
 * are reported to the callback. A failed operation may already have erased or changed flash.
 * This queue does not serialize direct flash operations from other users.
 * @param partition Zephyr flash-map partition ID.
 * @param offset Partition-relative page offset.
 * @param data Bytes to write.
 * @param size Number of bytes to write.
 * @param done Called once from the work queue without the application lock.
 * @return 0 when queued, otherwise a negative errno; no callback follows a submission error.
 */
int zf_flash_write_verified_async(uint8_t partition, off_t offset, const void *data, size_t size,
				  zf_flash_done_t done);

#endif
