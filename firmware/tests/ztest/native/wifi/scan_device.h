/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZF_TEST_SCAN_DEVICE_H
#define ZF_TEST_SCAN_DEVICE_H

#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/ethernet.h>

static scan_result_cb_t report_scan;
static int start_radio_scan(void);

static int radio_scan(const struct device *dev, struct net_if *iface, struct wifi_scan_params *params,
		      scan_result_cb_t callback)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(params);
	report_scan = callback;
	return start_radio_scan();
}

static int radio_connect(const struct device *dev, struct net_if *iface,
			 struct wifi_connect_req_params *params)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(params);
	return -ENOTSUP;
}

static int radio_disconnect(const struct device *dev, struct net_if *iface)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	return -ENOTSUP;
}

static int radio_status(const struct device *dev, struct net_if *iface, struct wifi_iface_status *status)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(status);
	return -ENOTSUP;
}

static void iface_init(struct net_if *iface)
{
	struct ethernet_context *ctx = net_if_l2_data(iface);

	net_if_flag_set(iface, NET_IF_NO_AUTO_START);
	net_if_flag_set(iface, NET_IF_UP);
	ctx->eth_if_type = L2_ETH_IF_TYPE_WIFI;
}

static const struct wifi_mgmt_ops radio_ops = {
	.scan = radio_scan,
	.connect = radio_connect,
	.disconnect = radio_disconnect,
	.iface_status = radio_status,
};
static const struct net_wifi_mgmt_offload iface_api = {
	.wifi_iface.iface_api.init = iface_init,
	.wifi_mgmt_api = &radio_ops,
};
NET_DEVICE_INIT(wifi_test, "wifi_test", NULL, NULL, NULL, NULL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
		&iface_api, ETHERNET_L2, NET_L2_GET_CTX_TYPE(ETHERNET_L2), 1500);

#endif
