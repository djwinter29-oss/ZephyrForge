/**
 * @file uart_shell.h
 * @brief Optional unauthenticated serial diagnostics, gated by saved settings.
 */
#ifndef ZEPHYRFORGE_UART_SHELL_H
#define ZEPHYRFORGE_UART_SHELL_H

#include <stdbool.h>

#include <zephyr/sys/util.h>

#if IS_ENABLED(CONFIG_ZF_UART_SHELL)
/**
 * @brief Stop the serial shell backend, which Zephyr starts before main, when it is not enabled.
 * @param enabled False shuts the backend down for this boot.
 */
void zf_uart_shell_init(bool enabled);
#else
static inline void zf_uart_shell_init(bool enabled)
{
	ARG_UNUSED(enabled);
}
#endif

#endif
