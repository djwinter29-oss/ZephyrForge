#include <string.h>
#include <zephyr/net/ssh/server.h>
#include <zephyr/ztest.h>

static unsigned int start_calls;
static struct net_in_addr test_address;
static struct k_thread start_thread;
K_SEM_DEFINE(server_started, 0, 1);
K_THREAD_STACK_DEFINE(start_stack, 16384);

static int test_server_start(struct ssh_server *sshd, const struct net_sockaddr *addr,
			    int host_key_index, const char *username, const char *password,
			    const int *keys, size_t key_count, ssh_server_event_callback_t server_cb,
			    ssh_transport_event_callback_t transport_cb, void *data)
{
	zassert_not_null(sshd);
	zassert_equal(host_key_index, 0);
	zassert_equal(strcmp(username, "zephyrforge"), 0);
	zassert_is_null(password);
	zassert_equal(key_count, 1);
	zassert_equal(keys[0], 1);
	zassert_not_null(server_cb);
	zassert_not_null(transport_cb);
	++start_calls;
	k_sem_give(&server_started);
	return 0;
}

#define ssh_server_start test_server_start
#include "../../../../src/transport/ssh_shell.c"
#undef ssh_server_start

static void reset(void *fixture)
{
	const struct flash_area *area;

	ARG_UNUSED(fixture);
	(void)ssh_keygen_free(0);
	(void)ssh_keygen_free(1);
	zassert_ok(flash_area_open(FIXED_PARTITION_ID(ssh_partition), &area));
	zassert_ok(flash_area_erase(area, 0, area->fa_size));
	flash_area_close(area);
	start_calls = 0;
	k_sem_reset(&server_started);
	struct net_if *iface = net_if_get_default();

	zassert_not_null(iface);
	zassert_equal(zsock_inet_pton(NET_AF_INET, "192.0.2.1", &test_address), 1);
	zassert_not_null(net_if_ipv4_addr_add(iface, &test_address, NET_ADDR_MANUAL, 0));
	int err = net_if_up(iface);

	zassert_true(err == 0 || err == -EALREADY);
}

ZTEST(ssh_shell, test_key_generation_waits_for_network)
{
	struct net_if *iface = net_if_get_default();
	uint8_t public_key[512];

	zassert_true(net_if_ipv4_addr_rm(iface, &test_address));
	zassert_ok(net_if_down(iface));
	k_thread_create(&start_thread, start_stack, K_THREAD_STACK_SIZEOF(start_stack), ssh_start,
			NULL, NULL, NULL, 7, 0, K_NO_WAIT);
	zassert_equal(k_sem_take(&server_started, K_MSEC(50)), -EAGAIN);
	zassert_true(ssh_keygen_export(0, false, SSH_HOST_KEY_FORMAT_DER,
				     public_key, sizeof(public_key)) < 0);
	zassert_not_null(net_if_ipv4_addr_add(iface, &test_address, NET_ADDR_MANUAL, 0));
	zassert_ok(net_if_up(iface));
	zassert_ok(k_sem_take(&server_started, K_SECONDS(5)));
	zassert_ok(k_thread_join(&start_thread, K_SECONDS(1)));
	zassert_equal(start_calls, 1);
}

ZTEST(ssh_shell, test_host_key_persists_across_reload)
{
	uint8_t before[512], after[512];

	zassert_ok(host_key_load());
	int length = ssh_keygen_export(0, false, SSH_HOST_KEY_FORMAT_DER, before, sizeof(before));

	zassert_true(length > 0);
	zassert_ok(ssh_keygen_free(0));
	zassert_ok(host_key_load());
	zassert_equal(ssh_keygen_export(0, false, SSH_HOST_KEY_FORMAT_DER, after, sizeof(after)), length);
	zassert_mem_equal(before, after, length);
}

ZTEST(ssh_shell, test_missing_volume_cannot_replace_provisioned_identity)
{
	const struct flash_area *area;

	zassert_ok(host_key_load());
	zassert_ok(ssh_keygen_free(0));
	zassert_ok(flash_area_open(FIXED_PARTITION_ID(ssh_partition), &area));
	zassert_ok(flash_area_erase(area, 0, area->fa_size - 4096));
	flash_area_close(area);
	zassert_equal(host_key_load(), -ENODATA);
	zassert_equal(host_key_load(), -ENODATA);
}

ZTEST(ssh_shell, test_initialized_volume_without_key_does_not_replace_identity)
{
	const struct flash_area *area;
	struct nvs_fs fs = {0};

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(ssh_partition), &area));
	fs.flash_device = area->fa_dev;
	fs.offset = area->fa_off;
	fs.sector_size = 4096;
	fs.sector_count = 2;
	zassert_ok(nvs_mount(&fs));
	zassert_equal(nvs_write(&fs, HOST_KEY_ID + 1, "interrupted", 11), 11);
	flash_area_close(area);
	zassert_equal(host_key_load(), -ENODATA);
	ssh_start(NULL, NULL, NULL);
	zassert_equal(start_calls, 0);
}

ZTEST(ssh_shell, test_corrupt_key_prevents_listener)
{
	const struct flash_area *area;
	struct nvs_fs fs = {0};

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(ssh_partition), &area));
	fs.flash_device = area->fa_dev;
	fs.offset = area->fa_off;
	fs.sector_size = 4096;
	fs.sector_count = 2;
	zassert_ok(nvs_mount(&fs));
	zassert_equal(nvs_write(&fs, HOST_KEY_ID, "invalid", 7), 7);
	flash_area_close(area);
	ssh_start(NULL, NULL, NULL);
	zassert_equal(start_calls, 0);
}

ZTEST(ssh_shell, test_start_requires_public_key_authentication)
{
	ssh_start(NULL, NULL, NULL);
	zassert_equal(start_calls, 1);
}

ZTEST_SUITE(ssh_shell, NULL, NULL, reset, NULL, NULL);
