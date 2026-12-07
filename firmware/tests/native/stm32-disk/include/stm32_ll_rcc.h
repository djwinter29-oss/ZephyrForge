/* Minimal STM32 SD HAL surface used by the real disk driver under native tests. */
#ifndef ZF_TEST_STM32_LL_RCC_H_
#define ZF_TEST_STM32_LL_RCC_H_

#include <stdint.h>

typedef enum { HAL_OK = 0, HAL_ERROR = 1, HAL_BUSY = 2, HAL_TIMEOUT = 3 } HAL_StatusTypeDef;
typedef enum { HAL_SD_CARD_TRANSFER = 4, HAL_SD_CARD_PROGRAMMING = 7 } HAL_SD_CardStateTypeDef;

typedef struct {
	volatile uint32_t MASK;
	volatile uint32_t DCTRL;
	volatile uint32_t IDMACTRL;
} SDMMC_TypeDef;
#define SDMMC_IDMA_IDMAEN 1U

#define SDMMC_BUS_WIDE_1B 0U
#define SDMMC_BUS_WIDE_4B 1U
#define SDMMC_BUS_WIDE_8B 2U
#define SDMMC_CLOCK_EDGE_RISING 0U
#define SDMMC_CLOCK_POWER_SAVE_ENABLE 1U
#define SDMMC_CLOCK_POWER_SAVE_DISABLE 0U
#define SDMMC_HARDWARE_FLOW_CONTROL_DISABLE 0U
#define SDMMC_CLOCK_BYPASS_DISABLE 0U
#define SDMMC_CLOCK_BYPASS_ENABLE 1U

typedef struct {
	SDMMC_TypeDef *Instance;
	struct {
		uint32_t ClockEdge, ClockBypass, ClockPowerSave, BusWide, HardwareFlowControl, ClockDiv;
	} Init;
	uint32_t ErrorCode;
	uint32_t CID[4];
	uint32_t CSD[4];
} SD_HandleTypeDef;

typedef struct {
	uint32_t LogBlockNbr;
	uint32_t LogBlockSize;
} HAL_SD_CardInfoTypeDef;

HAL_StatusTypeDef HAL_SD_Init(SD_HandleTypeDef *hsd);
HAL_StatusTypeDef HAL_SD_DeInit(SD_HandleTypeDef *hsd);
HAL_StatusTypeDef HAL_SD_ConfigWideBusOperation(SD_HandleTypeDef *hsd, uint32_t width);
HAL_StatusTypeDef HAL_SD_ReadBlocks_IT(SD_HandleTypeDef *hsd, uint8_t *buf, uint32_t start, uint32_t n);
HAL_StatusTypeDef HAL_SD_WriteBlocks_IT(SD_HandleTypeDef *hsd, uint8_t *buf, uint32_t start, uint32_t n);
HAL_StatusTypeDef HAL_SD_GetCardInfo(SD_HandleTypeDef *hsd, HAL_SD_CardInfoTypeDef *info);
HAL_StatusTypeDef HAL_SD_Erase(SD_HandleTypeDef *hsd, uint32_t first, uint32_t last);
HAL_StatusTypeDef HAL_SD_Abort(SD_HandleTypeDef *hsd);
HAL_SD_CardStateTypeDef HAL_SD_GetCardState(SD_HandleTypeDef *hsd);
void HAL_SD_IRQHandler(SD_HandleTypeDef *hsd);

#endif
