#ifndef ZF_TEST_SETTINGS_FLASH_FAKE_H
#define ZF_TEST_SETTINGS_FLASH_FAKE_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size);
int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size);

#endif
