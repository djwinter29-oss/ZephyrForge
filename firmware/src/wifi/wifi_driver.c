/* SPDX-License-Identifier: BSD-3-Clause */
#include "wifi/wifi_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#if defined(CONFIG_WIFI_NM)
#include <zephyr/net/wifi_nm.h>
#endif
#if defined(CONFIG_DT_HAS_INFINEON_AIROC_WIFI_ENABLED)
#include <airoc_wifi.h>
#include <whd_wifi_api.h>
#include <whd_wlioctl.h>
#endif

LOG_MODULE_REGISTER(zf_wifi_driver, LOG_LEVEL_INF);

#define WIFI_LINK_EVENTS (NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT)

static struct net_if *listen_iface;
static const struct wifi_mgmt_ops *wifi_ops;
static zf_wifi_driver_link_cb_t link_cb;
static zf_wifi_driver_scan_cb_t scan_cb;
static zf_wifi_driver_scan_error_cb_t scan_error_cb;
static zf_wifi_driver_scan_done_cb_t scan_done_cb;
static bool initialized;
#if !defined(CONFIG_WIFI_AIROC)
static struct net_mgmt_event_callback wifi_cb;
#endif
#if defined(CONFIG_WIFI_AIROC)
static struct net_mgmt_event_callback interface_cb;
#endif
static struct net_mgmt_event_callback dhcp_cb;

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
	ARG_UNUSED(cb);
	if (iface != listen_iface) {
		return;
	}
	switch (mgmt_event) {
	case NET_EVENT_IF_DOWN:
		link_cb(ZF_WIFI_DRIVER_EVENT_INTERFACE_DOWN);
		break;
	case NET_EVENT_WIFI_CONNECT_RESULT:
	case NET_EVENT_WIFI_DISCONNECT_RESULT:
	case NET_EVENT_IPV4_DHCP_BOUND:
		link_cb(ZF_WIFI_DRIVER_EVENT_LINK_CHANGED);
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
		scan_done_cb(status);
	} else if (status != 0) {
		scan_error_cb(status);
	} else if (result->ssid_length > ZF_SSID_MAX_BYTES) {
		scan_error_cb(-EBADMSG);
	} else {
		scan_cb(result->ssid, result->ssid_length, result->rssi, security_bits(result->security));
	}
}

/* Only scans need lossless delivery. Both station drivers expose a typed callback before net_mgmt queues events. */
static int start_scan(struct net_if *iface)
{
	const struct device *dev = net_if_get_device(iface);

	if (iface != listen_iface || dev == NULL || wifi_ops == NULL || wifi_ops->scan == NULL) {
		return -ENOTSUP;
	}
	if (!net_if_is_admin_up(iface)) {
		return -ENETDOWN;
	}
#if defined(CONFIG_WIFI_MGMT_FORCED_PASSIVE_SCAN)
	struct wifi_scan_params params = {.scan_type = WIFI_SCAN_TYPE_PASSIVE};

	return wifi_ops->scan(dev, iface, &params, scan_result);
#else
	return wifi_ops->scan(dev, iface, NULL, scan_result);
#endif
}

int zf_wifi_driver_init(struct net_if *iface, zf_wifi_driver_link_cb_t on_link,
			zf_wifi_driver_scan_cb_t on_scan, zf_wifi_driver_scan_error_cb_t on_scan_error,
			zf_wifi_driver_scan_done_cb_t on_scan_done)
{
	const struct device *dev;
	const struct net_wifi_mgmt_offload *api;

	if (initialized) {
		return -EALREADY;
	}
	if (iface == NULL || !net_if_is_wifi(iface) || on_link == NULL || on_scan == NULL ||
	    on_scan_error == NULL || on_scan_done == NULL) {
		return -EINVAL;
	}
	dev = net_if_get_device(iface);
	api = dev != NULL ? dev->api : NULL;
	wifi_ops = api != NULL ? api->wifi_mgmt_api : NULL;
#if defined(CONFIG_WIFI_NM)
	struct wifi_nm_instance *nm = wifi_nm_get_instance_iface(iface);

	if (nm != NULL) {
		wifi_ops = nm->ops;
	}
#endif
	if (wifi_ops == NULL || wifi_ops->scan == NULL || wifi_ops->connect == NULL ||
	    wifi_ops->disconnect == NULL || wifi_ops->iface_status == NULL) {
		return -ENOTSUP;
	}
	link_cb = on_link;
	scan_cb = on_scan;
	scan_error_cb = on_scan_error;
	scan_done_cb = on_scan_done;
	listen_iface = iface;
	initialized = true;
#if !defined(CONFIG_WIFI_AIROC)
	net_mgmt_init_event_callback(&wifi_cb, event_handler, WIFI_LINK_EVENTS);
	net_mgmt_add_event_callback(&wifi_cb);
#endif
#if defined(CONFIG_WIFI_AIROC)
	/* AIROC can drop the interface without a disconnect result and joins only after DHCP binds. */
	net_mgmt_init_event_callback(&interface_cb, event_handler, NET_EVENT_IF_DOWN);
	net_mgmt_add_event_callback(&interface_cb);
#endif
	net_mgmt_init_event_callback(&dhcp_cb, event_handler, NET_EVENT_IPV4_DHCP_BOUND);
	net_mgmt_add_event_callback(&dhcp_cb);
	return 0;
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

int zf_wifi_driver_connect(const zf_wifi_network_t *network)
{
	const char *end;
	size_t password_length;

	if (network == NULL || listen_iface == NULL) {
		return -EINVAL;
	}
	end = memchr(network->password, '\0', sizeof(network->password));
	if (network->ssid_length == 0 || network->ssid_length > ZF_SSID_MAX_BYTES || end == NULL ||
	    (network->auth != ZF_WIFI_AUTH_OPEN && network->auth != ZF_WIFI_AUTH_PERSONAL)) {
		return -EINVAL;
	}
	password_length = (size_t)(end - network->password);
	if ((network->auth == ZF_WIFI_AUTH_OPEN && password_length != 0) ||
	    (network->auth == ZF_WIFI_AUTH_PERSONAL && password_length < 8)) {
		return -EINVAL;
	}
	struct wifi_connect_req_params params = {
		.ssid = network->ssid,
		.ssid_length = network->ssid_length,
		.psk = (const uint8_t *)network->password,
		.psk_length = (uint8_t)password_length,
		.security = network->auth == ZF_WIFI_AUTH_PERSONAL ?
			WIFI_SECURITY_TYPE_PSK : WIFI_SECURITY_TYPE_NONE,
		.channel = WIFI_CHANNEL_ANY,
		.band = WIFI_FREQ_BAND_2_4_GHZ,
		.mfp = WIFI_MFP_OPTIONAL,
		.timeout = SYS_FOREVER_MS,
	};

	return net_mgmt(NET_REQUEST_WIFI_CONNECT, listen_iface, &params, sizeof(params));
}

int zf_wifi_driver_disconnect(void)
{
	return listen_iface == NULL ? -EINVAL :
				     net_mgmt(NET_REQUEST_WIFI_DISCONNECT, listen_iface, NULL, 0);
}

int zf_wifi_driver_scan(void)
{
	return listen_iface == NULL ? -EINVAL : start_scan(listen_iface);
}

int zf_wifi_driver_status(zf_wifi_driver_link_t *state)
{
	struct wifi_iface_status status = {0};
	bool has_address;
	int err;

	if (state == NULL || listen_iface == NULL) {
		return -EINVAL;
	}
	err = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, listen_iface, &status, sizeof(status));
	if (err != 0) {
		LOG_WRN("Wi-Fi interface status request failed: %d", err);
		return err;
	}
	has_address = net_if_ipv4_get_global_addr(listen_iface, NET_ADDR_PREFERRED) != NULL;
	if (state_is_down(status.state)) {
		err = confirm_down();
		if (err == 0 && !has_address) {
			*state = ZF_WIFI_DRIVER_LINK_DOWN;
		} else if (err == 0) {
			*state = ZF_WIFI_DRIVER_LINK_PENDING;
		} else if (err == -EBUSY) {
			*state = ZF_WIFI_DRIVER_LINK_ASSOCIATED;
		} else {
			return err;
		}
		return 0;
	}
	if (status.state != WIFI_STATE_COMPLETED) {
		*state = ZF_WIFI_DRIVER_LINK_PENDING;
		return 0;
	}
	*state = has_address ? ZF_WIFI_DRIVER_LINK_READY : ZF_WIFI_DRIVER_LINK_ASSOCIATED;
	return 0;
}
