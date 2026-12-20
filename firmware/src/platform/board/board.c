#include "platform/board/board.h"
#include "platform/board/board_pins.h"
#include "platform/soc/soc.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/linker-defs.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

LOG_MODULE_REGISTER(zf_board, LOG_LEVEL_INF);

static uint8_t uid[ZF_UID_SIZE];
static char serial[2 * ZF_UID_SIZE + 1];
static uint8_t reset_cause;
static zf_memory_inventory_t memory_inventory;

void zf_board_init(void)
{
	uint32_t cause = 0;
	int err = zf_soc_read_uid(uid);

	if (err) {
		memset(uid, 0, sizeof(uid));
		LOG_ERR("Hardware identity read failed or incomplete: %d", err);
	}
	zf_report_uid_hex(uid, serial);
	if (hwinfo_get_reset_cause(&cause) == 0) {
		reset_cause = zf_report_reset_cause(cause);
		(void)hwinfo_clear_reset_cause();
	}
	zf_soc_memory_inventory(&memory_inventory);
}

const uint8_t *zf_board_uid(void)
{
	return uid;
}

const char *zf_board_serial(void)
{
	return serial;
}

void zf_board_identity_snapshot(zf_identity_t *out)
{
	*out = (zf_identity_t){
		.ram_total_bytes = zf_soc_ram_bytes(),
		.ram_reserved_bytes = (uint32_t)((uintptr_t)_image_ram_end - (uintptr_t)_image_ram_start),
	};

	memcpy(out->uid, uid, sizeof(uid));
}

void zf_board_memory_snapshot(zf_memory_inventory_t *out)
{
	*out = memory_inventory;
}

void zf_board_config_snapshot(zf_config_t *out)
{
	zf_board_pin_snapshot(out);
	out->reset_cause = reset_cause;
}

static void reboot_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	sys_reboot(SYS_REBOOT_COLD);
}

K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_handler);

int zf_board_schedule_reboot(void)
{
	return k_work_reschedule(&reboot_work, K_MSEC(ZF_REBOOT_DELAY_MS)) < 0 ? -EIO : 0;
}
