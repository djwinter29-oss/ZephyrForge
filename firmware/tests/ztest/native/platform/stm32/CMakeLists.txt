cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(stm32_board_integration)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../..)
target_sources(app PRIVATE main.c
  ${ZF_ROOT}/src/platform/board/board.c
  ${ZF_ROOT}/src/platform/soc/stm32/soc.c
  ${ZF_ROOT}/src/platform/soc/stm32/pins.c
  ${ZF_ROOT}/src/platform/board/nucleo_h753zi/pins.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/crypto/sha256.c)
target_include_directories(app BEFORE PRIVATE include ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_SOC_FAMILY_STM32=1 CONFIG_ZF_STORAGE=1
  CONFIG_ZF_USB_MSC=1 CONFIG_ZF_LED=1 CONFIG_ZF_LED_GPIO=1)
if(ZF_TEST_NATIVE_SD)
  target_compile_definitions(app PRIVATE CONFIG_SPI_SDHC=0)
else()
  target_compile_definitions(app PRIVATE CONFIG_SPI_SDHC=1)
endif()
