/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZF_TEST_SCAN_DEVICE_H
#define ZF_TEST_SCAN_DEVICE_H

#include <zephyr/net/wifi_mgmt.h>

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

static void iface_init(struct net_if *iface)
{
	net_if_flag_set(iface, NET_IF_NO_AUTO_START);
	net_if_flag_set(iface, NET_IF_UP);
}

static const struct wifi_mgmt_ops radio_ops = {.scan = radio_scan};
static const struct net_wifi_mgmt_offload iface_api = {
	.wifi_iface.iface_api.init = iface_init,
	.wifi_mgmt_api = &radio_ops,
};
NET_DEVICE_INIT(wifi_test, "wifi_test", NULL, NULL, NULL, NULL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
		&iface_api, DUMMY_L2, NET_L2_GET_CTX_TYPE(DUMMY_L2), 1500);

#endif
