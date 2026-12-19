#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_ZF_WIFI)
#include "wifi/wifi_station_internal.h"
#include "app/runtime.h"

#include <errno.h>
#include <string.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zf_wifi, LOG_LEVEL_INF);

/* Blocking AIROC requests use their own queue so association never occupies the application thread. */
static struct k_work_q request_queue;
K_THREAD_STACK_DEFINE(request_stack, 4096);
static enum driver_action request_action;
static zf_wifi_network_t request_network;
static uint16_t request_scan_generation;

static void clear_request_network(void)
{
	volatile uint8_t *byte = (volatile uint8_t *)&request_network;

	for (size_t i = 0; i < sizeof(request_network); ++i) {
		byte[i] = 0;
	}
}

static int finish_submission(enum driver_action action, int result)
{
	if (result < 0 && action == DRIVER_CONNECT) {
		clear_request_network();
	}
	return result;
}

static void request_wakeup_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	zf_app_wakeup();
}

K_WORK_DEFINE(request_wakeup_work, request_wakeup_handler);

static void request_handler(struct k_work *work)
{
	enum driver_action action = request_action;
	zf_wifi_driver_link_t observed = ZF_WIFI_DRIVER_LINK_PENDING;
	int err;

	ARG_UNUSED(work);
	switch (action) {
	case DRIVER_CONNECT:
		err = zf_wifi_driver_connect(&request_network);
		break;
	case DRIVER_DISCONNECT:
		err = zf_wifi_driver_disconnect();
		break;
	case DRIVER_SCAN:
		err = zf_wifi_driver_scan();
		break;
	case DRIVER_STATUS:
		err = zf_wifi_driver_status(&observed);
		break;
	default:
		err = -EINVAL;
		break;
	}
	if (action == DRIVER_CONNECT) {
		clear_request_network();
	}
	if (err < 0 && action != DRIVER_STATUS) {
		LOG_ERR("Wi-Fi request %d failed: %d", action, err);
	}
	k_mutex_lock(&wifi_lock, K_FOREVER);
	request_result = (struct request_result){
		.action = action,
		.scan_generation = request_scan_generation,
		.status = err,
		.link = observed,
		.hint = request_link_hint,
	};
	k_mutex_unlock(&wifi_lock);
	zf_app_wakeup();
	if (k_work_submit_to_queue(&request_queue, &request_wakeup_work) < 0) {
		LOG_ERR("Wi-Fi request wakeup queue unavailable");
	}
}

K_WORK_DEFINE(request_work, request_handler);

void zf_wifi_station_worker_start(void)
{
	k_work_queue_start(&request_queue, request_stack, K_THREAD_STACK_SIZEOF(request_stack), 5, NULL);
}

bool zf_wifi_station_worker_busy(void)
{
	return k_work_busy_get(&request_work) != 0;
}

bool zf_wifi_station_worker_connecting(void)
{
	return request_action == DRIVER_CONNECT;
}

int zf_wifi_station_worker_submit(enum driver_action action, const zf_wifi_network_t *network,
				  uint16_t generation, enum link_hint hint)
{
	int err;

	request_action = action;
	request_scan_generation = generation;
	request_link_hint = hint;
	if (network != NULL) {
		request_network = *network;
	}
	err = k_work_submit_to_queue(&request_queue, &request_work);
	return finish_submission(action, err);
}

#if defined(ZF_TEST_WIFI_WORKER)
bool zf_wifi_station_worker_test_failure_scrubs_network(void)
{
	zf_wifi_network_t network = {.ssid = "test", .ssid_length = 4, .password = "credential"};
	const volatile uint8_t *byte = (const volatile uint8_t *)&request_network;

	request_network = network;
	(void)finish_submission(DRIVER_CONNECT, -EIO);
	for (size_t i = 0; i < sizeof(request_network); ++i) {
		if (byte[i] != 0) {
			return false;
		}
	}
	return true;
}
#endif
#endif
