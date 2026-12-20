#ifndef ZF_TEST_SETTINGS_WORK_FAKE_H
#define ZF_TEST_SETTINGS_WORK_FAKE_H

#include <stdbool.h>

void zf_test_settings_work_reset(void);
void zf_test_settings_work_defer(bool defer);
void zf_test_settings_work_fail(int error);
void zf_test_settings_work_run(void);

#endif
