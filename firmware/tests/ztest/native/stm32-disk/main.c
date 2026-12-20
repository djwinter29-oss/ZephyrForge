/* Exercises the patched STM32 SD memory-card driver against a narrow HAL model. */
#include <string.h>
#include <zephyr/ztest.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/reset.h>
#include <zephyr/storage/disk_access.h>

#include "sdmmc_stm32.c"

enum completion { COMPLETE, COMPLETE_ERROR, NEVER };

static struct {
	enum completion completion;
	HAL_SD_CardStateTypeDef card_state;
	HAL_StatusTypeDef init_result;
	int reads, writes, erases, aborts, deinits;
	const uint8_t *last_buf;
} hal;
static SDMMC_TypeDef regs;

int pinctrl_configure_pins(const pinctrl_soc_pin_t *pins, uint8_t cnt, uintptr_t reg)
{
	return 0;
}

int pinctrl_lookup_state(const struct pinctrl_dev_config *config, uint8_t id,
			 const struct pinctrl_state **state)
{
	*state = &config->states[0];
	return 0;
}

static int clk_on(const struct device *d, clock_control_subsys_t s) { return 0; }
static DEVICE_API(clock_control, clk_api) = { .on = clk_on, .off = clk_on };
DEVICE_DT_DEFINE(DT_NODELABEL(rcc), NULL, NULL, NULL, NULL, PRE_KERNEL_1, 0, &clk_api);

static int rst_toggle(const struct device *d, uint32_t id) { return 0; }
static int rst_status(const struct device *d, uint32_t id, uint8_t *s) { *s = 0; return 0; }
static DEVICE_API(reset, rst_api) = {
	.status = rst_status, .line_assert = rst_toggle, .line_deassert = rst_toggle,
	.line_toggle = rst_toggle,
};
DEVICE_DT_DEFINE(DT_NODELABEL(rstctl), NULL, NULL, NULL, NULL, PRE_KERNEL_1, 0, &rst_api);

HAL_StatusTypeDef HAL_SD_Init(SD_HandleTypeDef *h)
{
	h->CID[0] = 0x01020304U;
	h->CID[1] = 0x05060708U;
	h->CID[2] = 0x090A0B0CU;
	h->CID[3] = 0x0D0E0F00U;
	return hal.init_result;
}
HAL_StatusTypeDef HAL_SD_DeInit(SD_HandleTypeDef *h) { hal.deinits++; return HAL_OK; }
HAL_StatusTypeDef HAL_SD_ConfigWideBusOperation(SD_HandleTypeDef *h, uint32_t w) { return HAL_OK; }
HAL_StatusTypeDef HAL_SD_GetCardInfo(SD_HandleTypeDef *h, HAL_SD_CardInfoTypeDef *i)
{
	i->LogBlockNbr = 1024;
	i->LogBlockSize = 512;
	return HAL_OK;
}
void HAL_SD_IRQHandler(SD_HandleTypeDef *h) {}
HAL_SD_CardStateTypeDef HAL_SD_GetCardState(SD_HandleTypeDef *h) { return hal.card_state; }
HAL_StatusTypeDef HAL_SD_Erase(SD_HandleTypeDef *h, uint32_t first, uint32_t last)
{
	hal.erases++;
	return HAL_OK;
}

/* Worst case: abort reports failure and leaves the data path enabled. */
HAL_StatusTypeDef HAL_SD_Abort(SD_HandleTypeDef *h) { hal.aborts++; return HAL_TIMEOUT; }

static HAL_StatusTypeDef start(SD_HandleTypeDef *h, const uint8_t *buf)
{
	h->Instance->MASK = h->Instance->DCTRL = h->Instance->IDMACTRL = 1U;
	hal.last_buf = buf;
	if (hal.completion != NEVER) {
		h->ErrorCode = hal.completion == COMPLETE ? 0 : 1;
		h->Instance->MASK = h->Instance->DCTRL = h->Instance->IDMACTRL = 0U;
		HAL_SD_RxCpltCallback(h);
	}
	return HAL_OK;
}
HAL_StatusTypeDef HAL_SD_ReadBlocks_IT(SD_HandleTypeDef *h, uint8_t *b, uint32_t s, uint32_t n)
{
	hal.reads++;
	return start(h, b);
}
HAL_StatusTypeDef HAL_SD_WriteBlocks_IT(SD_HandleTypeDef *h, uint8_t *b, uint32_t s, uint32_t n)
{
	hal.writes++;
	return start(h, b);
}

static void *setup(void)
{
	uint8_t cid[16];

	stm32_sdmmc_priv_1.hsd.Instance = &regs;
	/* The device is registered but never initialized: no CID may be exposed. */
	zassert_equal(stm32_sdmmc_access_status(&stm32_sdmmc_info), DISK_STATUS_UNINIT);
	zassert_equal(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, cid), -ENODATA);
	return NULL;
}

static void before(void *f)
{
	memset(&hal, 0, sizeof(hal));
	memset(&regs, 0, sizeof(regs));
	hal.card_state = HAL_SD_CARD_TRANSFER;
	zassert_ok(stm32_sdmmc_access_init(&stm32_sdmmc_info));
	zassert_equal(stm32_sdmmc_access_status(&stm32_sdmmc_info), DISK_STATUS_OK);
	hal.deinits = 0;
}

static void assert_fenced(void)
{
	zassert_equal(regs.MASK, 0U);
	zassert_equal(regs.DCTRL, 0U);
	zassert_equal(regs.IDMACTRL, 0U);
	zassert_equal(hal.aborts, 1);
	zassert_equal(hal.deinits, 1);
	zassert_equal(stm32_sdmmc_access_status(&stm32_sdmmc_info), DISK_STATUS_UNINIT);
}

ZTEST_SUITE(stm32_disk, NULL, setup, before, NULL, NULL);

ZTEST(stm32_disk, test_cid_is_wire_order_and_validated)
{
	uint8_t cid[16];
	const uint8_t expected[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0};

	zassert_ok(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, cid));
	zassert_mem_equal(cid, expected, sizeof(cid));
	zassert_equal(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, NULL), -EINVAL);

	/* A failed re-initialization must not expose the previous card's CID. */
	hal.init_result = HAL_ERROR;
	zassert_equal(stm32_sdmmc_access_init(&stm32_sdmmc_info), -EIO);
	zassert_equal(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, cid), -ENODATA);
	zassert_equal(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, NULL), -EINVAL);
	hal.init_result = HAL_OK;

	zassert_ok(stm32_sdmmc_access_init(&stm32_sdmmc_info));
	zassert_ok(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, cid));
	zassert_ok(stm32_sdmmc_access_deinit(&stm32_sdmmc_priv_1));
	zassert_equal(disk_access_ioctl("SD", DISK_IOCTL_GET_SD_CID, cid), -ENODATA);
}

ZTEST(stm32_disk, test_completed_transfers_succeed)
{
	uint8_t buf[512] = {0};

	zassert_ok(disk_access_read("SD", buf, 0, 1));
	zassert_ok(disk_access_write("SD", buf, 0, 1));
	zassert_equal(hal.deinits, 0);
	zassert_equal(stm32_sdmmc_access_status(&stm32_sdmmc_info), DISK_STATUS_OK);

	hal.completion = COMPLETE_ERROR;
	zassert_equal(disk_access_write("SD", buf, 0, 1), -EIO);
	zassert_equal(hal.writes, 2);
}

ZTEST(stm32_disk, test_missing_completion_times_out_without_replay)
{
	uint8_t buf[512] = {0};
	int64_t start = k_uptime_get();

	hal.completion = NEVER;
	zassert_equal(disk_access_write("SD", buf, 0, 1), -ETIMEDOUT);
	zassert_between_inclusive(k_uptime_get() - start, 1000, 3000);
	zassert_equal(hal.writes, 1);
	assert_fenced();

	hal.deinits = hal.aborts = 0;
	zassert_ok(stm32_sdmmc_access_init(&stm32_sdmmc_info));
	hal.deinits = hal.aborts = 0;
	zassert_equal(disk_access_read("SD", buf, 0, 1), -ETIMEDOUT);
	zassert_equal(hal.reads, 1);
	assert_fenced();
}

ZTEST(stm32_disk, test_late_completion_does_not_satisfy_next_transfer)
{
	uint8_t buf[512] = {0};

	hal.completion = NEVER;
	zassert_equal(disk_access_read("SD", buf, 0, 1), -ETIMEDOUT);
	HAL_SD_RxCpltCallback(&stm32_sdmmc_priv_1.hsd);
	hal.completion = NEVER;
	zassert_ok(stm32_sdmmc_access_init(&stm32_sdmmc_info));
	zassert_equal(disk_access_read("SD", buf, 0, 1), -ETIMEDOUT);
}

ZTEST(stm32_disk, test_stuck_card_ready_times_out_without_replay)
{
	uint8_t buf[512] = {0};

	hal.card_state = HAL_SD_CARD_PROGRAMMING;
	zassert_equal(disk_access_write("SD", buf, 0, 1), -ETIMEDOUT);
	zassert_equal(hal.writes, 1);
	assert_fenced();
}

ZTEST(stm32_disk, test_erase_ready_wait_is_bounded_without_replay)
{
	zassert_ok(disk_access_erase("SD", 0, 1, DISK_ACCESS_ERASE_PHYSICAL));
	zassert_equal(hal.erases, 1);
	hal.card_state = HAL_SD_CARD_PROGRAMMING;
	int64_t start = k_uptime_get();

	zassert_equal(disk_access_erase("SD", 0, 1, DISK_ACCESS_ERASE_PHYSICAL), -ETIMEDOUT);
	zassert_between_inclusive(k_uptime_get() - start, 1000, 3000);
	zassert_equal(hal.erases, 2);
	assert_fenced();
}
