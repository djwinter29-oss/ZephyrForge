#ifndef ZF_STM32_BOARD_TEST_LL_UTILS_H
#define ZF_STM32_BOARD_TEST_LL_UTILS_H

#include <stdint.h>

extern uint16_t zf_test_flash_size_kib;

static inline uint16_t LL_GetFlashSize(void)
{
	return zf_test_flash_size_kib;
}

#endif
