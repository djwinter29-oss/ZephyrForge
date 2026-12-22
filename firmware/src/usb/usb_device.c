#include "usb/usb_device.h"
#include "usb/usb_internal.h"
#include "usb/usb_msc.h"
#include "platform/board/board.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/usb/usbd.h>

LOG_MODULE_DECLARE(zf_usb, LOG_LEVEL_INF);

#define ZF_USB_VID 0xCAFE
#define ZF_USB_PID 0x4021

#if defined(CONFIG_ZF_USB_PUBLICATION_TEST)
int zf_usb_device_enable(void)
{
	return 0;
}

int zf_usb_device_disable(void)
{
	return 0;
}

int zf_usb_device_init(void)
{
	return 0;
}
#else
USBD_DEVICE_DEFINE(zephyrforge_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), ZF_USB_VID, ZF_USB_PID);
USBD_DESC_LANG_DEFINE(zephyrforge_lang);
USBD_DESC_MANUFACTURER_DEFINE(zephyrforge_manufacturer, "djwinter29");
static uint8_t product_ascii[] = "ZF-00000";
static struct usbd_desc_node zephyrforge_product = {
	.str = {
		.utype = USBD_DUT_STRING_PRODUCT,
		.ascii7 = true,
	},
	.ptr = product_ascii,
	.bLength = USB_STRING_DESCRIPTOR_LENGTH("ZF-00000"),
	.bDescriptorType = USB_DESC_STRING,
};
#if IS_ENABLED(CONFIG_ZF_USB_MSC)
USBD_DESC_CONFIG_DEFINE(zephyrforge_config_name, "HID + SD storage");
#else
USBD_DESC_CONFIG_DEFINE(zephyrforge_config_name, "HID management");
#endif
USBD_CONFIGURATION_DEFINE(zephyrforge_config, 0, 100, &zephyrforge_config_name);

/* The serial is Report 1's 8-byte UID; Zephyr's hwinfo serial would carry only the 6-byte MAC. */
static uint8_t serial_ascii[2 * ZF_UID_SIZE + 1];
static struct usbd_desc_node zephyrforge_serial = {
	.str = {
		.utype = USBD_DUT_STRING_SERIAL_NUMBER,
		.ascii7 = true,
	},
	.ptr = serial_ascii,
	.bLength = USB_STRING_DESCRIPTOR_LENGTH("0000000000000000"),
	.bDescriptorType = USB_DESC_STRING,
};
static const struct device *const hid = DEVICE_DT_GET(DT_NODELABEL(zephyrforge_hid));

int zf_usb_device_enable(void)
{
	return usbd_enable(&zephyrforge_usbd);
}

int zf_usb_device_disable(void)
{
	return usbd_disable(&zephyrforge_usbd);
}

int zf_usb_device_init(void)
{
	static const char *msc_blocklist[] = {NULL, NULL};
	int err;

	if (!device_is_ready(hid)) {
		LOG_ERR("HID device not ready");
		return -ENODEV;
	}
	err = zf_usb_hid_register(hid);
	if (err) {
		return err;
	}
	/* Mass storage is optional: keep HID management when its disk proxy cannot register. */
	if (zf_usb_msc_init() != 0) {
		msc_blocklist[0] = "msc_0";
	}
	memcpy(serial_ascii, zf_board_serial(), sizeof(serial_ascii));
	memcpy(product_ascii + 3, serial_ascii + 7, 5);

	err = usbd_add_descriptor(&zephyrforge_usbd, &zephyrforge_lang);
	err = err ? err : usbd_add_descriptor(&zephyrforge_usbd, &zephyrforge_manufacturer);
	err = err ? err : usbd_add_descriptor(&zephyrforge_usbd, &zephyrforge_product);
	err = err ? err : usbd_add_descriptor(&zephyrforge_usbd, &zephyrforge_serial);
	err = err ? err : usbd_add_configuration(&zephyrforge_usbd, USBD_SPEED_FS, &zephyrforge_config);
	err = err ? err : usbd_register_all_classes(&zephyrforge_usbd, USBD_SPEED_FS, 1, msc_blocklist);
	if (err) {
		LOG_ERR("USB device setup failed: %d", err);
		return err;
	}
	usbd_device_set_code_triple(&zephyrforge_usbd, USBD_SPEED_FS, 0, 0, 0);
	err = usbd_init(&zephyrforge_usbd);
	err = err ? err : usbd_enable(&zephyrforge_usbd);
	if (err) {
		LOG_ERR("USB enable failed: %d", err);
	}
	return err;
}
#endif
