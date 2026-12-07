#include "transport/ssh_shell.h"

#include <errno.h>
#include <string.h>
#include <mbedtls/platform_util.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/nvs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/ssh/keygen.h>
#include <zephyr/net/ssh/server.h>
#include <zephyr/shell/shell_ssh.h>
#include <zephyr/storage/flash_map.h>

LOG_MODULE_REGISTER(zf_ssh, LOG_LEVEL_INF);

#define HOST_KEY_ID 1u
#define HOST_KEY_MAX_SIZE 2048u

static const uint8_t authorized_key[] = {
#include "zf_ssh_authorized_key.inc"
	0
};
static const int authorized_key_indices[] = {1};

/** Load the per-device key, generating it only when no key has ever been saved. */
static int host_key_load(void)
{
	const struct flash_area *area;
	struct flash_pages_info page;
	struct nvs_fs fs = {0};
	uint8_t key[HOST_KEY_MAX_SIZE];
	uint8_t verify[HOST_KEY_MAX_SIZE];
	bool erased = true;
	ssize_t length;
	int err;

	err = flash_area_open(PARTITION_ID(ssh_partition), &area);
	if (err != 0) {
		return err;
	}
	err = flash_get_page_info_by_offs(area->fa_dev, area->fa_off, &page);
	if (err != 0) {
		goto out;
	}
	if (page.start_offset != area->fa_off || page.size == 0 || area->fa_size % page.size != 0 ||
	    area->fa_size / page.size < 3) {
		err = -EINVAL;
		goto out;
	}
	fs.flash_device = area->fa_dev;
	fs.offset = area->fa_off;
	fs.sector_size = page.size;
	fs.sector_count = area->fa_size / page.size - 1;
	for (size_t offset = 0; offset < area->fa_size; offset += sizeof(verify)) {
		size_t length = MIN(sizeof(verify), area->fa_size - offset);

		err = flash_area_read(area, offset, verify, length);
		if (err != 0) {
			goto out;
		}
		for (size_t i = 0; i < length; ++i) {
			erased &= verify[i] == 0xff;
		}
	}
	if (erased) {
		const uint32_t started = 0;
		uint32_t persisted = UINT32_MAX;
		size_t marker_offset = area->fa_size - page.size;

		/* Keep the provisioning latch outside NVS so recovery cannot make a used store look virgin. */
		err = flash_area_write(area, marker_offset, &started, sizeof(started));
		if (err != 0) {
			goto out;
		}
		err = flash_area_read(area, marker_offset, &persisted, sizeof(persisted));
		if (err != 0 || persisted != started) {
			err = err != 0 ? err : -EIO;
			goto out;
		}
	}
	err = nvs_mount(&fs);
	if (err != 0) {
		goto out;
	}
	length = nvs_read(&fs, HOST_KEY_ID, key, sizeof(key));
	if (length > 0 && length <= sizeof(key)) {
		err = ssh_keygen_import(0, true, SSH_HOST_KEY_FORMAT_DER, key, length);
		goto out;
	}
	if (length != -ENOENT) {
		err = length < 0 ? (int)length : -EINVAL;
		goto out;
	}
	if (!erased) {
		err = -ENODATA;
		goto out;
	}
	err = ssh_keygen(0, SSH_HOST_KEY_TYPE_RSA, 2048);
	if (err != 0) {
		goto out;
	}
	length = ssh_keygen_export(0, true, SSH_HOST_KEY_FORMAT_DER, key, sizeof(key));
	if (length <= 0) {
		err = length < 0 ? (int)length : -EIO;
		goto out;
	}
	ssize_t written = nvs_write(&fs, HOST_KEY_ID, key, length);

	if (written != length) {
		err = written < 0 ? (int)written : -EIO;
		goto out;
	}
	ssize_t read = nvs_read(&fs, HOST_KEY_ID, verify, sizeof(verify));

	if (read != length || memcmp(key, verify, length) != 0) {
		err = read < 0 ? (int)read : -EIO;
	}
out:
	mbedtls_platform_zeroize(key, sizeof(key));
	mbedtls_platform_zeroize(verify, sizeof(verify));
	flash_area_close(area);
	return err;
}

static void ssh_start(void *a, void *b, void *c)
{
	struct net_sockaddr_in bind_addr = {
		.sin_family = NET_AF_INET,
		.sin_port = net_htons(CONFIG_SSH_PORT),
		.sin_addr = {.s_addr = NET_INADDR_ANY},
	};
	int err;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	/* ESP32-S3 needs an active RF entropy source; SSH images also disable Wi-Fi modem sleep. */
	LOG_INF("SSH waiting for an IPv4 link before initializing keys");
	for (;;) {
		struct net_if *iface = net_if_get_default();

		if (iface != NULL && net_if_is_up(iface) &&
		    net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED) != NULL) {
			break;
		}
		k_sleep(K_SECONDS(1));
	}
	err = ssh_keygen_import(1, false, SSH_HOST_KEY_FORMAT_PEM, authorized_key, sizeof(authorized_key));
	if (err == 0) {
		err = host_key_load();
	}
	if (err == 0) {
		err = ssh_server_start(ssh_server_instance(0), (const struct net_sockaddr *)&bind_addr,
				       0, "zephyrforge", NULL, authorized_key_indices,
				       ARRAY_SIZE(authorized_key_indices), shell_sshd_event_callback,
				       shell_sshd_transport_event_callback, NULL);
	}
	if (err != 0) {
		LOG_ERR("SSH initialization failed: %d; USB management remains available", err);
		return;
	}
	LOG_INF("SSH diagnostics starting on port %u (public-key authentication)", CONFIG_SSH_PORT);
}

K_THREAD_DEFINE(zf_ssh_start, 12288, ssh_start, NULL, NULL, NULL, 7, 0, SYS_FOREVER_MS);

void zf_ssh_shell_init(bool enabled)
{
	if (!enabled) {
		LOG_INF("SSH diagnostics disabled by saved settings");
		return;
	}
	k_thread_start(zf_ssh_start);
}
