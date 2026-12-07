#include "transport/uart_shell.h"

#include <zephyr/shell/shell_uart.h>

void zf_uart_shell_init(bool enabled)
{
	if (!enabled) {
		shell_uninit(shell_backend_uart_get_ptr(), NULL);
	}
}
