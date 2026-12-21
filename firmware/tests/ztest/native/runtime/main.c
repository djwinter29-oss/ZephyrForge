/* SPDX-License-Identifier: BSD-3-Clause */
#include "app/runtime.h"
#include "management/control.h"
#include "sd_init.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "storage/storage_export.h"
#include "storage/storage_policy.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/drivers/sdhc.h>
#include <zephyr/sd/sd.h>
#include <zephyr/sd/sd_spec.h>
#include <zephyr/sd/sdmmc.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

K_SEM_DEFINE(flash_entered, 0, 1);
K_SEM_DEFINE(flash_release, 0, 1);
K_SEM_DEFINE(discard_done, 0, 1);
K_SEM_DEFINE(job_entered, 0, 1);
K_SEM_DEFINE(job_release, 0, 1);
K_SEM_DEFINE(cancelled_job_done, 0, 1);
K_THREAD_STACK_DEFINE(discard_stack, 2048);
static struct k_thread discard_thread;
extern struct k_mutex app_lock;

ZTEST(runtime, test_application_mutex_timing_includes_the_entire_recursive_section)
{
	zf_app_lock_timing_t timing;

	zf_app_lock();
	k_sleep(K_MSEC(20));
	zf_app_lock();
	k_sleep(K_MSEC(20));
	zf_app_unlock();
	k_sleep(K_MSEC(20));
	zf_app_unlock();
	zf_app_lock_timing_snapshot(&timing);
	zassert_true(timing.hold_ms >= 60, "recursive acquisition must not reset the outer hold timer");
}

static bool pause_flash;
static bool pause_flash_read;
static bool fail_flash;
static bool corrupt_flash;
static size_t test_flash_alignment;
static size_t flash_written_size;
static size_t test_area_size;
static bool misalign_area;
static unsigned int flash_erases;
static unsigned int flash_reads;
static unsigned int fail_flash_read_at;
static unsigned int reboots;
static unsigned int write_attempts;
static unsigned int read_retries;
static unsigned int media_opens;
static int discard_result;
static int write_error;
static bool job_media_present;
static const struct device *const detect = DEVICE_DT_GET(DT_NODELABEL(gpio0));

int zf_test_flash_open(uint8_t partition, const struct flash_area **area)
{
	static struct flash_area altered;
	int err = flash_area_open(partition, area);

	if (!err && (test_area_size || misalign_area)) {
		altered = **area;
		if (test_area_size) {
			altered.fa_size = test_area_size;
		}
		if (misalign_area) {
			++altered.fa_off;
		}
		*area = &altered;
	}
	return err;
}

int zf_test_flash_erase(const struct flash_area *area, off_t offset, size_t size)
{
	++flash_erases;
	if (pause_flash) {
		k_sem_give(&flash_entered);
		zassert_ok(k_sem_take(&flash_release, K_SECONDS(2)));
	}
	return flash_area_erase(area, offset, size);
}

int zf_test_flash_write(const struct flash_area *area, off_t offset, const void *data, size_t size)
{
	uint8_t corrupt[256];

	flash_written_size = size;
	if (fail_flash) {
		return -EIO;
	}
	if (corrupt_flash) {
		zassert_true(size <= sizeof(corrupt));
		memcpy(corrupt, data, size);
		corrupt[0] ^= 1;
		return flash_area_write(area, offset, corrupt, size);
	}
	return flash_area_write(area, offset, data, size);
}

int zf_test_flash_read(const struct flash_area *area, off_t offset, void *data, size_t size)
{
	++flash_reads;
	if (pause_flash_read) {
		k_sem_give(&flash_entered);
		zassert_ok(k_sem_take(&flash_release, K_SECONDS(2)));
	}
	if (flash_reads == fail_flash_read_at) {
		return -EIO;
	}
	return flash_area_read(area, offset, data, size);
}

uint32_t zf_test_flash_align(const struct flash_area *area)
{
	return test_flash_alignment ? test_flash_alignment : flash_area_align(area);
}

int zf_board_schedule_reboot(void)
{
	++reboots;
	return 0;
}

int zf_storage_media_open(bool usb, zf_storage_t *storage)
{
	++media_opens;
	storage->initialized = true;
	storage->block_count = 4096;
	storage->bus_mode = ZF_STORAGE_BUS_SD4;
	storage->bus_clock_hz = 40000000;
	storage->filesystem_format = usb ? 0 : 2;
	return 0;
}

int zf_storage_media_close(void)
{
	return 0;
}

bool zf_storage_media_cleanup_pending(void)
{
	return false;
}

int64_t zf_storage_media_time(void)
{
	return k_uptime_get();
}

static void wait_storage(bool usb)
{
	int64_t deadline = k_uptime_get() + 2000;
	zf_storage_t status;

	do {
		zf_storage_snapshot(&status);
		if (!status.msc_transition_pending && status.msc_enabled == usb &&
		    (usb || !zf_storage_in_use()) &&
		    (usb || (status.sample_valid && status.filesystem_format != 0))) {
			return;
		}
		k_sleep(K_MSEC(5));
	} while (k_uptime_get() < deadline);
	zassert_unreachable("storage ownership did not settle");
}

static void storage_job(void *context, bool cancelled)
{
	ARG_UNUSED(context);
	zassert_false(cancelled);
	k_sem_give(&job_entered);
	zassert_ok(k_sem_take(&job_release, K_SECONDS(2)));
	job_media_present = zf_storage_media_present();
}

static void cancelled_storage_job(void *context, bool cancelled)
{
	ARG_UNUSED(context);
	zassert_true(cancelled);
	k_sem_give(&cancelled_job_done);
}

static void discard_settings(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	discard_result = zf_settings_load();
	k_sem_give(&discard_done);
}

static uint8_t control(uint8_t opcode, uint8_t argument, uint8_t flags)
{
	uint8_t request[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 7};
	uint8_t result[ZF_CONTROL_SIZE];

	request[2] = opcode;
	request[3] = flags;
	request[4] = argument;
	zf_app_lock();
	zassert_true(zf_control_usb_set(request, sizeof(request), k_uptime_get()));
	zf_control_usb_get(result);
	zf_app_unlock();
	return result[3];
}

static uint8_t result_status(void)
{
	uint8_t result[ZF_CONTROL_SIZE];

	zf_app_lock();
	zf_control_usb_get(result);
	zf_app_unlock();
	return result[3];
}

static void wait_save(uint8_t terminal)
{
	int64_t deadline = k_uptime_get() + 2000;
	uint8_t status;

	do {
		status = result_status();
		if (status != ZF_STATUS_PENDING) {
			zassert_equal(status, terminal);
			return;
		}
		k_sleep(K_MSEC(5));
	} while (k_uptime_get() < deadline);
	zassert_unreachable("settings write did not complete");
}

static int sd_request(const struct device *dev, struct sdhc_command *cmd, struct sdhc_data *data)
{
	ARG_UNUSED(dev);
	memset(cmd->response, 0, sizeof(cmd->response));
	if (cmd->opcode == SD_SEND_STATUS) {
		cmd->response[0] = SD_R1_RDY_DATA | (SDMMC_R1_TRANSFER << 9);
	} else if (cmd->opcode == SD_APP_CMD) {
		cmd->response[0] = SD_R1_APP_CMD;
	} else if (cmd->opcode == SD_WRITE_SINGLE_BLOCK || cmd->opcode == SD_WRITE_MULTIPLE_BLOCK) {
		++write_attempts;
		zassert_equal(cmd->retries, 0, "uncertain writes must not be retried by any host");
		data->bytes_xfered = data->block_size;
		return write_error;
	} else if (cmd->opcode == SD_READ_SINGLE_BLOCK) {
		read_retries = cmd->retries;
		memset(data->data, 0, data->block_size);
	} else if (cmd->opcode == SD_APP_SEND_NUM_WRITTEN_BLK) {
		sys_put_be32(1, data->data);
	}
	return 0;
}

static int sd_busy(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static DEVICE_API(sdhc, sd_api) = {
	.request = sd_request,
	.card_busy = sd_busy,
};
DEVICE_DEFINE(test_sd, "test_sd", NULL, NULL, NULL, NULL, POST_KERNEL,
	      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, &sd_api);

ZTEST(runtime, test_sd_partial_write_is_not_replayed_and_reads_keep_their_retry_budget)
{
	struct sd_card card = {
		.sdhc = DEVICE_GET(test_sd),
		.block_count = 16,
		.block_size = 512,
		.flags = SD_HIGH_CAPACITY_FLAG,
		.type = CARD_SDMMC,
	};
	uint8_t data[1024] __aligned(4) = {0};

	k_mutex_init(&card.lock);
	write_attempts = 0;
	write_error = -ETIMEDOUT;
	zassert_equal(sdmmc_write_blocks(&card, data, 0, 2), -EIO);
	zassert_equal(write_attempts, 1);
	write_error = 0;
	zassert_ok(sdmmc_write_blocks(&card, data, 0, 1));
	zassert_equal(write_attempts, 2);
	zassert_ok(sdmmc_read_blocks(&card, data, 0, 1));
	zassert_equal(read_retries, CONFIG_SD_DATA_RETRIES);
}

static struct {
	bool card_four_bit;
	bool card_high_speed;
	bool spi;
	int width_command_error;
	int width_io_error;
	unsigned int width_commands;
	unsigned int width_io_calls;
	unsigned int speed_switches;
} sd_init_fake;

static int sd_init_request(const struct device *dev, struct sdhc_command *cmd, struct sdhc_data *data)
{
	ARG_UNUSED(dev);
	memset(cmd->response, 0, sizeof(cmd->response));
	switch (cmd->opcode) {
	case SD_APP_CMD:
		cmd->response[0] = sd_init_fake.spi ? 0 : SD_R1_APP_CMD;
		break;
	case SD_APP_SEND_OP_COND:
		cmd->response[0] = sd_init_fake.spi ? 0 : SD_OCR_PWR_BUSY_FLAG | SD_OCR_CARD_CAP_FLAG;
		break;
	case SD_SPI_READ_OCR:
		cmd->response[1] = SD_OCR_CARD_CAP_FLAG;
		break;
	case SD_SEND_RELATIVE_ADDR:
		cmd->response[0] = 0x12340000;
		break;
	case SD_APP_SEND_SCR:
		memset(data->data, 0, data->block_size);
		sys_put_be32(0x02018000 | (sd_init_fake.card_four_bit ? 0x00040000 : 0), data->data);
		break;
	case SD_SWITCH:
		if (data == NULL) {
			++sd_init_fake.width_commands;
			zassert_equal(cmd->arg, 2);
			return sd_init_fake.width_command_error;
		}
		memset(data->data, 0, data->block_size);
		((uint8_t *)data->data)[13] = sd_init_fake.card_high_speed ? HIGH_SPEED_BUS_SPEED : 0;
		if ((cmd->arg & BIT(31)) != 0) {
			++sd_init_fake.speed_switches;
			((uint8_t *)data->data)[16] = 1;
		}
		break;
	case SD_ALL_SEND_CID:
	case SD_SEND_CID:
	case SD_SEND_CSD:
		if (data != NULL) {
			memset(data->data, 0, data->block_size);
		}
		break;
	case SD_SELECT_CARD:
		break;
	default:
		zassert_unreachable("unexpected SD initialization command %u", cmd->opcode);
	}
	return 0;
}

static int sd_init_set_io(const struct device *dev, struct sdhc_io *io)
{
	ARG_UNUSED(dev);
	if (io->bus_width == SDHC_BUS_WIDTH4BIT) {
		++sd_init_fake.width_io_calls;
		return sd_init_fake.width_io_error;
	}
	return 0;
}

static DEVICE_API(sdhc, sd_init_api) = {
	.request = sd_init_request,
	.set_io = sd_init_set_io,
};
DEVICE_DEFINE(test_sd_init, "test_sd_init", NULL, NULL, NULL, NULL, POST_KERNEL,
	      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, &sd_init_api);

static struct sd_card sd_init_card(bool host_four_bit, bool host_high_speed)
{
	struct sd_card card = {
		.sdhc = DEVICE_GET(test_sd_init),
		.flags = SD_SDHC_FLAG,
		.host_props = {
			.f_max = host_high_speed ? 50000000 : 25000000,
			.bus_4_bit_support = host_four_bit,
			.host_caps = {.high_spd_support = host_high_speed},
		},
		.bus_io = {.bus_width = SDHC_BUS_WIDTH1BIT},
	};

	return card;
}

ZTEST(runtime, test_sd_bus_width_is_independent_of_high_speed)
{
	const struct {
		bool host_four_bit;
		bool card_four_bit;
		bool host_high_speed;
		bool card_high_speed;
		bool expect_four_bit;
	} cases[] = {
		{true, true, false, true, true},
		{true, true, true, false, true},
		{true, false, false, true, false},
		{false, true, false, true, false},
		{true, true, true, true, true},
	};

	for (size_t i = 0; i < ARRAY_SIZE(cases); ++i) {
		struct sd_card card = sd_init_card(cases[i].host_four_bit, cases[i].host_high_speed);

		memset(&sd_init_fake, 0, sizeof(sd_init_fake));
		sd_init_fake.card_four_bit = cases[i].card_four_bit;
		sd_init_fake.card_high_speed = cases[i].card_high_speed;
		zassert_ok(sdmmc_card_init(&card), "case %zu", i);
		zassert_equal(sd_init_fake.width_commands, cases[i].expect_four_bit, "case %zu", i);
		zassert_equal(sd_init_fake.width_io_calls, cases[i].expect_four_bit, "case %zu", i);
		zassert_equal(card.bus_io.bus_width,
			      cases[i].expect_four_bit ? SDHC_BUS_WIDTH4BIT : SDHC_BUS_WIDTH1BIT, "case %zu", i);
		zassert_equal(sd_init_fake.speed_switches,
			      cases[i].host_high_speed && cases[i].card_high_speed, "case %zu", i);
	}
}

ZTEST(runtime, test_sd_legacy_width_errors_are_propagated)
{
	struct sd_card card = sd_init_card(true, false);

	memset(&sd_init_fake, 0, sizeof(sd_init_fake));
	sd_init_fake.card_four_bit = true;
	sd_init_fake.width_command_error = -EIO;
	zassert_equal(sdmmc_card_init(&card), -EIO);
	zassert_equal(sd_init_fake.width_io_calls, 0);

	card = sd_init_card(true, false);
	sd_init_fake.width_command_error = 0;
	sd_init_fake.width_io_error = -ENOTSUP;
	zassert_equal(sdmmc_card_init(&card), -ENOTSUP);
	zassert_equal(sd_init_fake.width_io_calls, 1);
}

ZTEST(runtime, test_sd_spi_does_not_negotiate_native_bus_width)
{
	struct sd_card card = sd_init_card(true, false);

	memset(&sd_init_fake, 0, sizeof(sd_init_fake));
	sd_init_fake.spi = true;
	sd_init_fake.card_four_bit = true;
	card.host_props.is_spi = true;
	zassert_ok(sdmmc_card_init(&card));
	zassert_equal(sd_init_fake.width_commands, 0);
	zassert_equal(card.bus_io.bus_width, SDHC_BUS_WIDTH1BIT);
}

static void assert_settings_busy(void)
{
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t key[ZF_BLE_KEY_MAX];
	uint8_t length = 99;
	uint8_t password_length = 98;
	uint8_t key_length = 97;
	uint8_t unchanged[ZF_WIFI_PASSWORD_SIZE];

	memset(ssid, 0xA5, sizeof(ssid));
	memset(password, 0xA5, sizeof(password));
	memset(key, 0xA5, sizeof(key));
	memset(unchanged, 0xA5, sizeof(unchanged));
	zassert_equal(-EBUSY, zf_settings_read_wifi(ssid, &length, password, &password_length));
	zassert_mem_equal(unchanged, ssid, sizeof(ssid));
	zassert_mem_equal(unchanged, password, sizeof(password));
	zassert_equal(99, length);
	zassert_equal(98, password_length);
	zassert_equal(-EBUSY, zf_settings_read_wifi(NULL, &length, NULL, &password_length));
	zassert_equal(99, length);
	zassert_equal(98, password_length);
	zassert_equal(-EBUSY, zf_settings_read_ble_key(key, &length));
	zassert_mem_equal(unchanged, key, sizeof(key));
	zassert_equal(99, length);
	zassert_equal(-EBUSY, zf_settings_read_ble_key(NULL, &key_length));
	zassert_equal(97, key_length);
	zassert_equal(-EBUSY, zf_settings_write_wifi((const uint8_t *)"new", 3, (const uint8_t *)"password", 8));
	zassert_equal(-EBUSY, zf_settings_clear_wifi());
	zassert_equal(-EBUSY, zf_settings_set_ble_key(NULL, 0));
	zassert_equal(-EBUSY, zf_settings_save());
	zassert_equal(-EBUSY, zf_settings_load());
}

ZTEST(runtime, test_settings_worker_releases_the_app_lock_and_preserves_terminal_results)
{
	uint8_t length;

	pause_flash = true;
	fail_flash = true;
	test_flash_alignment = 32;
	zf_app_lock();
	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	zf_app_unlock();
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	zassert_ok(k_sem_take(&flash_entered, K_SECONDS(1)));
	zassert_equal(result_status(), ZF_STATUS_PENDING);
	uint8_t usb_request[ZF_CONTROL_SIZE] = {ZF_CONTROL_REPORT_VERSION, 8, ZF_OP_REBOOT, 1};

	zf_app_lock();
	zassert_false(zf_control_usb_set(usb_request, sizeof(usb_request), k_uptime_get()));
	assert_settings_busy();
	zf_app_unlock();
	k_sem_give(&flash_release);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(reboots, 1);
	zf_app_lock();
	zassert_ok(zf_settings_read_wifi(NULL, &length, NULL, NULL));
	zassert_equal(0, length);
	zf_app_unlock();
}

ZTEST(runtime, test_successful_settings_save_schedules_reboot)
{
	uint8_t length;

	pause_flash = true;
	test_flash_alignment = 32;
	zf_app_lock();
	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	zf_app_unlock();
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	zassert_ok(k_sem_take(&flash_entered, K_SECONDS(1)));
	k_sem_give(&flash_release);
	wait_save(ZF_STATUS_COMPLETED);
	zassert_equal(256, flash_written_size);
	zassert_equal(reboots, 1);
	zassert_equal(result_status(), ZF_STATUS_COMPLETED);
	zf_app_lock();
	zassert_ok(zf_settings_read_wifi(NULL, &length, NULL, NULL));
	zassert_equal(4, length);
	zf_app_unlock();
	zassert_ok(zf_settings_load());
	zf_app_lock();
	zassert_ok(zf_settings_read_wifi(NULL, &length, NULL, NULL));
	zassert_equal(4, length);
	zf_app_unlock();
}

ZTEST(runtime, test_discard_is_independent_of_app_lock_and_rejects_all_access)
{
	uint8_t length;

	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	pause_flash_read = true;
	zf_app_lock();
	k_thread_create(&discard_thread, discard_stack, K_THREAD_STACK_SIZEOF(discard_stack), discard_settings,
			NULL, NULL, NULL, 5, 0, K_NO_WAIT);
	int entered = k_sem_take(&flash_entered, K_SECONDS(1));

	if (entered) {
		zf_app_unlock();
		zassert_ok(entered, "discard must not acquire the application lock");
	}
	assert_settings_busy();
	zf_app_unlock();
	k_sem_give(&flash_release);
	zassert_ok(k_sem_take(&discard_done, K_SECONDS(1)));
	zassert_ok(discard_result);
	zf_app_lock();
	zassert_ok(zf_settings_read_wifi(NULL, &length, NULL, NULL));
	zassert_equal(0, length);
	zf_app_unlock();
}

ZTEST(runtime, test_save_failure_does_not_reset_cache_during_other_flash_io)
{
	zf_app_lock();
	zassert_ok(zf_settings_write_wifi((const uint8_t *)"home", 4, NULL, 0));
	zf_app_unlock();
	pause_flash_read = true;
	k_thread_create(&discard_thread, discard_stack, K_THREAD_STACK_SIZEOF(discard_stack), discard_settings,
			NULL, NULL, NULL, 5, 0, K_NO_WAIT);
	zassert_ok(k_sem_take(&flash_entered, K_SECONDS(1)));
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(reboots, 1);
	zf_app_lock();
	assert_settings_busy();
	zf_app_unlock();
	k_sem_give(&flash_release);
	zassert_ok(k_sem_take(&discard_done, K_SECONDS(1)));
	zassert_ok(discard_result);
}

ZTEST(runtime, test_settings_save_erases_only_the_first_page)
{
	const uint8_t partition = PARTITION_ID(storage_partition);
	const struct flash_area *area;
	const uint8_t sentinel = 0x5a;
	uint8_t value;

	zassert_ok(flash_area_open(partition, &area));
	zassert_ok(flash_area_write(area, 300, &sentinel, sizeof(sentinel)));
	zassert_ok(flash_area_write(area, 4096, &sentinel, sizeof(sentinel)));
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_COMPLETED);
	zassert_ok(flash_area_read(area, 300, &value, sizeof(value)));
	zassert_equal(0xff, value);
	zassert_ok(flash_area_read(area, 4096, &value, sizeof(value)));
	zassert_equal(sentinel, value);
	flash_area_close(area);
}

ZTEST(runtime, test_settings_save_rejects_invalid_geometry_before_erase)
{
	test_area_size = 128;
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(1, reboots);
	zassert_equal(0, flash_erases);
	zassert_equal(0, flash_written_size);
}

ZTEST(runtime, test_settings_save_rejects_misaligned_area_before_erase)
{
	misalign_area = true;
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(1, reboots);
	zassert_equal(0, flash_erases);
	zassert_equal(0, flash_written_size);
}

ZTEST(runtime, test_settings_save_rejects_invalid_alignment_before_erase)
{
	test_flash_alignment = 512;
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(1, reboots);
	zassert_equal(0, flash_erases);
	zassert_equal(0, flash_written_size);
}

ZTEST(runtime, test_settings_save_reports_verification_mismatch)
{
	corrupt_flash = true;
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(1, flash_erases);
	zassert_equal(1, reboots);
}

ZTEST(runtime, test_settings_save_reports_read_failure_after_erase)
{
	fail_flash_read_at = 1;
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_PENDING);
	wait_save(ZF_STATUS_FAILED);
	zassert_equal(1, flash_erases);
	zassert_equal(256, flash_written_size);
	zassert_equal(1, reboots);
}

ZTEST(runtime, test_verification_failure_reloads_the_valid_new_record)
{
	const uint8_t expected_ssid[] = "new-network";
	const uint8_t expected_password[] = "new-password";
	const uint8_t expected_key[] = {0, 0x80, 0};
	uint8_t ssid[ZF_SSID_MAX_BYTES];
	char password[ZF_WIFI_PASSWORD_SIZE];
	uint8_t key[ZF_BLE_KEY_MAX];
	uint8_t ssid_length;
	uint8_t password_length;
	uint8_t key_length;

	zassert_ok(zf_settings_write_wifi(expected_ssid, sizeof(expected_ssid) - 1,
					 expected_password, sizeof(expected_password) - 1));
	zassert_ok(zf_settings_set_ble_key(expected_key, sizeof(expected_key)));
	fail_flash_read_at = flash_reads + 1;
	zassert_equal(-EIO, zf_settings_save());
	zassert_equal(256, flash_written_size);
	zassert_ok(zf_settings_read_wifi(NULL, &ssid_length, NULL, &password_length));
	zassert_ok(zf_settings_read_ble_key(NULL, &key_length));
	zassert_equal(0, ssid_length);
	zassert_equal(0, password_length);
	zassert_equal(0, key_length);

	fail_flash_read_at = 0;
	zassert_ok(zf_settings_load());
	zassert_ok(zf_settings_read_wifi(ssid, &ssid_length, password, &password_length));
	zassert_ok(zf_settings_read_ble_key(key, &key_length));
	zassert_equal(sizeof(expected_ssid) - 1, ssid_length);
	zassert_equal(sizeof(expected_password) - 1, password_length);
	zassert_equal(sizeof(expected_key), key_length);
	zassert_mem_equal(expected_ssid, ssid, ssid_length);
	zassert_mem_equal(expected_password, password, sizeof(expected_password));
	zassert_mem_equal(expected_key, key, key_length);
}

ZTEST(runtime, test_storage_exclusive_job_blocks_mutations_but_not_management_reads)
{
	zf_storage_t stale_snapshot;
	zf_storage_t snapshot;

	zf_storage_snapshot(&stale_snapshot);
	zassert_true(stale_snapshot.sample_valid);
	zassert_ok(zf_storage_run_exclusive(storage_job, NULL));
	zf_storage_service_publish(&stale_snapshot, false);
	zf_storage_snapshot(&snapshot);
	zassert_false(snapshot.sample_valid);
	zassert_true(zf_storage_in_use());
	zassert_equal(zf_storage_request(true, 7), -EBUSY);
	zassert_ok(k_sem_take(&job_entered, K_SECONDS(1)));
	zassert_true(zf_storage_in_use());
	zassert_equal(zf_storage_request(true, 7), -EBUSY);
	zassert_equal(control(ZF_OP_SAVE, 0, 0), ZF_STATUS_BUSY);
	zassert_equal(control(ZF_OP_REBOOT, 0, 1), ZF_STATUS_BUSY);
	k_sem_give(&job_release);
	wait_storage(false);
	zassert_true(job_media_present);

	zassert_ok(zf_storage_request(true, 7));
	zf_storage_result_read(7);
	wait_storage(true);
	zassert_equal(control(ZF_OP_REBOOT, 0, 1), ZF_STATUS_BUSY);
	zassert_ok(zf_storage_request(false, 8));
	zf_storage_result_read(8);
	wait_storage(false);
}

ZTEST(runtime, test_card_replacement_during_an_exclusive_job_invalidates_the_old_media)
{
	unsigned int opens_before = media_opens;

	zassert_ok(zf_storage_run_exclusive(storage_job, NULL));
	zassert_ok(k_sem_take(&job_entered, K_SECONDS(1)));
	zassert_ok(gpio_emul_input_set(detect, 3, 0));
	zassert_ok(gpio_emul_input_set(detect, 3, 1));
	k_sem_give(&job_release);
	wait_storage(false);
	zassert_false(job_media_present, "the replacement card must not inherit the running job");
	zassert_true(media_opens > opens_before, "replacement media must be reopened");
}

ZTEST(runtime, test_replacement_before_exclusive_dispatch_cancels_without_running_io)
{
	unsigned int opens_before = media_opens;

	zassert_ok(zf_storage_run_exclusive(cancelled_storage_job, NULL));
	zassert_ok(gpio_emul_input_set(detect, 3, 0));
	zassert_ok(gpio_emul_input_set(detect, 3, 1));
	zassert_ok(k_sem_take(&cancelled_job_done, K_SECONDS(1)));
	wait_storage(false);
	zassert_true(media_opens > opens_before, "replacement media must be reopened");
}

static void *setup(void)
{
	zassert_true(device_is_ready(detect));
	zf_storage_init();
	zassert_ok(gpio_emul_input_set(detect, 3, 1));
	zf_storage_export_attach();
	zf_storage_start();
	wait_storage(false);
	return NULL;
}

static void before(void *fixture)
{
	const struct flash_area *area;

	ARG_UNUSED(fixture);
	pause_flash = pause_flash_read = fail_flash = corrupt_flash = false;
	test_flash_alignment = flash_written_size = test_area_size = 0;
	misalign_area = false;
	flash_erases = flash_reads = fail_flash_read_at = 0;
	reboots = 0;
	wait_storage(false);
	zassert_ok(flash_area_open(PARTITION_ID(storage_partition), &area));
	zassert_ok(flash_area_erase(area, 0, area->fa_size));
	flash_area_close(area);
	zassert_ok(zf_settings_load());
	zf_app_lock();
	zf_control_init();
	zf_app_unlock();
	flash_reads = 0;
}

ZTEST_SUITE(runtime, NULL, setup, before, NULL, NULL);
