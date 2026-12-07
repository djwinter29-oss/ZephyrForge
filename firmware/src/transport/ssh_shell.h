/**
 * @file ssh_shell.h
 * @brief Optional authenticated network diagnostics.
 */
#ifndef ZEPHYRFORGE_SSH_SHELL_H
#define ZEPHYRFORGE_SSH_SHELL_H

#include <stdbool.h>

#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_ZF_SSH_SHELL)
/**
 * @brief Start SSH initialization outside the management thread; failures are logged and leave SSH off.
 * @param enabled False leaves SSH stopped for this boot.
 */
void zf_ssh_shell_init(bool enabled);
#else
static inline void zf_ssh_shell_init(bool enabled)
{
	ARG_UNUSED(enabled);
}
#endif

#endif
