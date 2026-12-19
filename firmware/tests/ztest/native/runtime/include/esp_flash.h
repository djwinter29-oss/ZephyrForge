/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZF_TEST_ESP_FLASH_H
#define ZF_TEST_ESP_FLASH_H

#include <stdint.h>

#define ESP_OK 0
typedef struct esp_flash_t esp_flash_t;
extern esp_flash_t *esp_flash_default_chip;
int esp_flash_get_physical_size(esp_flash_t *chip, uint32_t *size);

#endif
