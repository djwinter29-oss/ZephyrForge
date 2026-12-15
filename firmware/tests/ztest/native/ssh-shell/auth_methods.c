/* SPDX-License-Identifier: BSD-3-Clause */
#include <string.h>

#include <zephyr/ztest.h>

#include "ssh_transport.h"

static void check_methods(bool server, const char *password, size_t key_count, uint32_t expected)
{
	static struct ssh_transport transport;
	static struct ssh_server sshd;
	struct net_sockaddr_storage addr = {.ss_family = NET_AF_INET};

	memset(&sshd, 0, sizeof(sshd));
	strcpy(sshd.password, password);
	sshd.authorized_keys_len = key_count;

	/* An invalid socket stops startup after authentication policy is initialized. */
	zassert_true(ssh_transport_start(&transport, server, &sshd, -1,
					net_sad(&addr), 0, NULL, NULL) < 0);
	zassert_equal(transport.auths_allowed_mask, expected);
	ssh_transport_close(&transport);
}

ZTEST(ssh_auth_methods, test_server_advertises_only_configured_methods)
{
	check_methods(true, "", 0, 0);
	check_methods(true, "", 1, BIT(SSH_AUTH_PUBKEY));
	check_methods(true, "test-password", 0, BIT(SSH_AUTH_PASSWORD));
	check_methods(true, "test-password", 1, BIT(SSH_AUTH_PASSWORD) | BIT(SSH_AUTH_PUBKEY));
}

ZTEST(ssh_auth_methods, test_client_retains_all_supported_methods)
{
	check_methods(false, "", 0, BIT(SSH_AUTH_NONE) | BIT(SSH_AUTH_PASSWORD) | BIT(SSH_AUTH_PUBKEY));
}

ZTEST_SUITE(ssh_auth_methods, NULL, NULL, NULL, NULL, NULL);
