#include "storage/storage_internal.h"

#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_storage, LOG_LEVEL_INF);

static const struct gpio_dt_spec detect = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), sd_detect_gpios);
static struct gpio_callback detect_callback;
static atomic_t removal_pending;

static void detect_changed(const struct device *port, struct gpio_callback *callback, gpio_port_pins_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(callback);
	ARG_UNUSED(pins);
	int present = gpio_pin_get_dt(&detect);

	if (present <= 0) {
		atomic_set(&removal_pending, 1);
		if (present < 0) {
			LOG_ERR("SD card-detect read failed: %d", present);
		}
	}
	zf_storage_worker_wakeup();
}

int zf_storage_gpio_read_presence(void)
{
	int present = gpio_pin_get_dt(&detect);

	if (atomic_set(&removal_pending, 0) != 0) {
		k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
		zf_storage_internal.media_removed = true;
		++zf_storage_internal.media_generation;
		zf_storage_internal.last_presence = false;
		zf_storage_internal.worker_busy = true;
		zf_storage_internal.snapshot.sample_valid = false;
		k_mutex_unlock(&zf_storage_snapshot_lock);
		return present < 0 ? present : 0;
	}
	return present;
}

bool zf_storage_gpio_card_present(void)
{
	int present = gpio_pin_get_dt(&detect);

	if (present < 0) {
		LOG_ERR("SD card-detect read failed: %d", present);
		return false;
	}
	return present > 0 && atomic_get(&removal_pending) == 0;
}

bool zf_storage_media_present(void)
{
	int present = gpio_pin_get_dt(&detect);
	bool removed_now = false;
	bool available;

	k_mutex_lock(&zf_storage_snapshot_lock, K_FOREVER);
	if ((present <= 0 || atomic_get(&removal_pending)) && !zf_storage_internal.media_removed) {
		zf_storage_internal.media_removed = true;
		++zf_storage_internal.media_generation;
		zf_storage_internal.last_presence = false;
		removed_now = true;
	}
	available = !zf_storage_internal.media_removed && present > 0;
	k_mutex_unlock(&zf_storage_snapshot_lock);
	if (removed_now) {
		LOG_ERR("Exclusive media job lost its original card: card detection %d", present);
	}
	return available;
}

int zf_storage_gpio_init(bool *interrupt_enabled, int *initial_presence)
{
	int err = gpio_is_ready_dt(&detect) ? gpio_pin_configure_dt(&detect, GPIO_INPUT) : -ENODEV;
	int present = err == 0 ? gpio_pin_get_dt(&detect) : err;

	*interrupt_enabled = false;
	*initial_presence = present;
	if (err == 0) {
		err = present < 0 ? present : 0;
		if (err == 0) {
			gpio_init_callback(&detect_callback, detect_changed, BIT(detect.pin));
			err = gpio_add_callback(detect.port, &detect_callback);
			if (err == 0) {
				err = gpio_pin_interrupt_configure_dt(&detect, GPIO_INT_EDGE_BOTH);
			}
			if (err == 0) {
				*interrupt_enabled = true;
			} else {
				int remove_err = gpio_remove_callback(detect.port, &detect_callback);

				if (remove_err != 0) {
					LOG_WRN("SD card-detect callback removal failed: %d", remove_err);
				}
				LOG_WRN("SD card-detect interrupt unavailable; polling every %d ms",
					ZF_STORAGE_POLL_MS);
				err = 0;
			}
		}
	}
	return err;
}
