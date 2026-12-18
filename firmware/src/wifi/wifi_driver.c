/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#if defined(CONFIG_DT_HAS_INFINEON_AIROC_WIFI_ENABLED)
#include <airoc_wifi.h>
#include <whd_wifi_api.h>
#include <whd_wlioctl.h>
#endif

LOG_MODULE_REGISTER(zf_wifi_driver, LOG_LEVEL_INF);

#define WIFI_EVENTS (NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT)

static struct net_if *listen_iface;
static zf_wifi_driver_event_cb_t event_cb;
static zf_wifi_driver_scan_cb_t scan_cb;
static struct net_mgmt_event_callback wifi_cb;
#if defined(CONFIG_WIFI_AIROC)
static struct net_mgmt_event_callback interface_cb;
static struct net_mgmt_event_callback dhcp_cb;
#endif

static uint8_t security_bits(enum wifi_security_type security)
{
	switch (security) {
	case WIFI_SECURITY_TYPE_NONE:
		return 0;
	case WIFI_SECURITY_TYPE_WEP:
		return ZF_WIFI_SECURITY_PRIVACY;
	case WIFI_SECURITY_TYPE_WPA_PSK:
		return ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_WPA;
	case WIFI_SECURITY_TYPE_PSK:
	case WIFI_SECURITY_TYPE_PSK_SHA256:
	case WIFI_SECURITY_TYPE_SAE:
	case WIFI_SECURITY_TYPE_SAE_H2E:
	case WIFI_SECURITY_TYPE_SAE_AUTO:
	/* The supported drivers use this value for mixed modes that include WPA2 or WPA3. */
	case WIFI_SECURITY_TYPE_WPA_AUTO_PERSONAL:
		return ZF_WIFI_SECURITY_PRIVACY | ZF_WIFI_SECURITY_RSN;
	default:
		return ZF_WIFI_SECURITY_PRIVACY;
	}
}

static void event_handler(struct net_mgmt_event_callback *cb, uint64_t mgmt_event, struct net_if *iface)
{
	const struct wifi_status *status =
		cb->info != NULL && cb->info_length >= sizeof(*status) ? cb->info : NULL;

	if (iface != listen_iface) {
		return;
	}
	/* AIROC completes both requests synchronously. Their untagged echoes can outlive the request. */
	if (IS_ENABLED(CONFIG_WIFI_AIROC) &&
	    (mgmt_event == NET_EVENT_WIFI_CONNECT_RESULT || mgmt_event == NET_EVENT_WIFI_DISCONNECT_RESULT)) {
		return;
	}
	switch (mgmt_event) {
	case NET_EVENT_IF_DOWN:
		event_cb(ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN, 0);
		break;
	case NET_EVENT_WIFI_CONNECT_RESULT:
		if (status == NULL || status->status != 0) {
			event_cb(ZF_WIFI_DRIVER_EVENT_CONNECT_FAILED, status != NULL ? status->status : -EIO);
		} else {
			event_cb(ZF_WIFI_DRIVER_EVENT_UP, 0);
		}
		break;
	case NET_EVENT_IPV4_DHCP_BOUND:
		event_cb(ZF_WIFI_DRIVER_EVENT_UP, 0);
		break;
	case NET_EVENT_WIFI_DISCONNECT_RESULT:
		if (status == NULL) {
			event_cb(ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED, -EIO);
		} else {
			switch (status->status) {
			case WIFI_REASON_DISCONN_SUCCESS:
			case WIFI_REASON_DISCONN_UNSPECIFIED:
			case WIFI_REASON_DISCONN_USER_REQUEST:
			case WIFI_REASON_DISCONN_AP_LEAVING:
			case WIFI_REASON_DISCONN_INACTIVITY:
				event_cb(ZF_WIFI_DRIVER_EVENT_DISCONNECTED, 0);
				break;
			default:
				event_cb(ZF_WIFI_DRIVER_EVENT_DISCONNECT_FAILED, status->status);
				break;
			}
		}
		break;
	default:
		break;
	}
}

static void scan_result(struct net_if *iface, int status, struct wifi_scan_result *result)
{
	if (iface != listen_iface) {
		return;
	}
	if (result == NULL) {
		event_cb(ZF_WIFI_DRIVER_EVENT_SCAN_DONE, status);
	} else if (status != 0 || result->ssid_length > ZF_SSID_MAX_BYTES) {
		event_cb(ZF_WIFI_DRIVER_EVENT_SCAN_INVALID, status != 0 ? status : -EBADMSG);
	} else {
		scan_cb(result->ssid, result->ssid_length, result->rssi, security_bits(result->security));
	}
}

/* Only scans need lossless delivery. Both station drivers expose a typed callback before net_mgmt queues events. */
static int start_scan(struct net_if *iface)
{
	const struct device *dev = net_if_get_device(iface);
	const struct net_wifi_mgmt_offload *api = dev != NULL ? dev->api : NULL;

	if (iface != listen_iface || api == NULL || api->wifi_mgmt_api == NULL || api->wifi_mgmt_api->scan == NULL) {
		return -ENOTSUP;
	}
	if (!net_if_is_admin_up(iface)) {
		return -ENETDOWN;
	}
#if defined(CONFIG_WIFI_MGMT_FORCED_PASSIVE_SCAN)
	struct wifi_scan_params params = {.scan_type = WIFI_SCAN_TYPE_PASSIVE};

	return api->wifi_mgmt_api->scan(dev, iface, &params, scan_result);
#else
	return api->wifi_mgmt_api->scan(dev, iface, NULL, scan_result);
#endif
}

void zf_wifi_driver_listen(struct net_if *iface, zf_wifi_driver_event_cb_t on_event, zf_wifi_driver_scan_cb_t on_scan)
{
	event_cb = on_event;
	scan_cb = on_scan;
	listen_iface = iface;
	net_mgmt_init_event_callback(&wifi_cb, event_handler, WIFI_EVENTS);
	net_mgmt_add_event_callback(&wifi_cb);
#if defined(CONFIG_WIFI_AIROC)
	/* AIROC can drop the interface without a disconnect result and joins only after DHCP binds. */
	net_mgmt_init_event_callback(&interface_cb, event_handler, NET_EVENT_IF_DOWN);
	net_mgmt_add_event_callback(&interface_cb);
	net_mgmt_init_event_callback(&dhcp_cb, event_handler, NET_EVENT_IPV4_DHCP_BOUND);
	net_mgmt_add_event_callback(&dhcp_cb);
#endif
}

static bool state_is_down(enum wifi_iface_state state)
{
	return state == WIFI_STATE_DISCONNECTED || state == WIFI_STATE_INTERFACE_DISABLED ||
	       state == WIFI_STATE_INACTIVE;
}

static int confirm_down(void)
{
#if defined(CONFIG_DT_HAS_INFINEON_AIROC_WIFI_ENABLED)
	/* WHD clears its local role even if disassociation fails. Query the radio, not the cached role. */
	uint8_t bssid[WIFI_MAC_ADDR_LEN] = {0};
	whd_interface_t radio = airoc_wifi_get_whd_interface();

	if (radio == NULL) {
		return -ENODEV;
	}
	whd_result_t result = whd_wifi_get_ioctl_buffer(radio, WLC_GET_BSSID, bssid, sizeof(bssid));

	if (result != WHD_WLAN_NOTASSOCIATED) {
		return result == WHD_SUCCESS ? -EBUSY : -EIO;
	}
#endif
	return 0;
}

int zf_wifi_driver_request(zf_wifi_driver_action_t action, struct net_if *iface,
			   const zf_wifi_network_t *network)
{
	if (iface == NULL || (action == ZF_WIFI_DRIVER_CONNECT && network == NULL)) {
		return -EINVAL;
	}

	switch (action) {
	case ZF_WIFI_DRIVER_DISCONNECT: {
		int err = net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);

		if (err != 0 || !IS_ENABLED(CONFIG_WIFI_AIROC)) {
			return err;
		}
		err = confirm_down();
		return err == 0 ? ZF_WIFI_DRIVER_LINK_DOWN : err;
	}
	case ZF_WIFI_DRIVER_CONNECT: {
		const char *end = memchr(network->password, '\0', sizeof(network->password));
		size_t password_length;

		if (network->ssid_length == 0 || network->ssid_length > ZF_SSID_MAX_BYTES || end == NULL) {
			return -EINVAL;
		}
		password_length = (size_t)(end - network->password);
		if (password_length != 0 && password_length < 8) {
			return -EINVAL;
		}
		struct wifi_connect_req_params params = {
			.ssid = network->ssid,
			.ssid_length = network->ssid_length,
			.psk = (const uint8_t *)network->password,
			.psk_length = (uint8_t)password_length,
			.security = network->password[0] ? WIFI_SECURITY_TYPE_PSK : WIFI_SECURITY_TYPE_NONE,
			.channel = WIFI_CHANNEL_ANY,
			.band = WIFI_FREQ_BAND_2_4_GHZ,
			.mfp = WIFI_MFP_OPTIONAL,
			.timeout = SYS_FOREVER_MS,
		};

		return net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &params, sizeof(params));
	}
	case ZF_WIFI_DRIVER_SCAN:
		return start_scan(iface);
	case ZF_WIFI_DRIVER_VERIFY_UP: {
		struct wifi_iface_status status = {0};
		int err = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status));

		if (err != 0) {
			LOG_WRN("Wi-Fi interface status request failed: %d", err);
			return err;
		}
		if (state_is_down(status.state)) {
			err = confirm_down();
			return err == 0 ? ZF_WIFI_DRIVER_LINK_DOWN : err;
		}
		if (status.state != WIFI_STATE_COMPLETED) {
			return -EAGAIN;
		}
		return net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED) == NULL ? -EADDRNOTAVAIL : 0;
	}
	case ZF_WIFI_DRIVER_VERIFY_DOWN: {
		struct wifi_iface_status status = {0};
		int err = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status));

		if (err == 0 && !state_is_down(status.state)) {
			err = -EBUSY;
		}
		if (err == 0 && net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED) != NULL) {
			err = -EBUSY;
		}
		if (err == 0) {
			err = confirm_down();
		}
		if (err != 0 && err != -EBUSY) {
			LOG_WRN("Wi-Fi disconnect verification failed: %d", err);
		}
		return err;
	}
	default:
		return -EINVAL;
	}
}
