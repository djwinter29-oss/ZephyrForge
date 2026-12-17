#ifndef ZF_TEST_SETTINGS_WORK_FAKE_H
#define ZF_TEST_SETTINGS_WORK_FAKE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

void zf_test_settings_work_reset(void);
void zf_test_settings_work_defer(bool defer);
void zf_test_settings_work_fail(int error);
void zf_test_settings_work_run(void);
void zf_test_settings_reboot(void);
int zf_test_settings_read(uint8_t partition, off_t offset, void *record, size_t size);
int zf_test_settings_write(uint8_t partition, off_t offset, const void *record, size_t size);

#endif
