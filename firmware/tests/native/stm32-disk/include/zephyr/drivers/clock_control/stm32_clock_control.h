/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZF_TEST_STM32_CLOCK_CONTROL_H_
#define ZF_TEST_STM32_CLOCK_CONTROL_H_

#include <stdint.h>
#include <zephyr/devicetree.h>

/** Clock selection passed to the test's clock-controller model. */
struct stm32_pclken {
	uint32_t bus; /**< Clock bus selector. */
	uint32_t enr; /**< Clock enable bits. */
};

#define STM32_CLOCK_CONTROL_NODE DT_NODELABEL(rcc)
#define STM32_DT_INST_CLOCKS(inst) \
	{{.bus = DT_INST_CLOCKS_CELL(inst, bus), .enr = DT_INST_CLOCKS_CELL(inst, bits)}}

#endif
