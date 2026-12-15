cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(board_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE management/${ZF_TEST_BOARD}.c management/fakes.c
  ${ZF_ROOT}/src/management/control.c
  ${ZF_ROOT}/src/management/credential_stage.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/settings/settings.c)
target_include_directories(app PRIVATE management ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_LED=0 CONFIG_ZF_STORAGE=0
  CONFIG_ZF_USB_MSC=0 CONFIG_ZF_STORAGE_BENCHMARK=0)
if(ZF_TEST_BOARD STREQUAL "pico_board")
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_RP2040 ZF_BOARD_MODEL=ZF_BOARD_PICO
    CONFIG_ZF_WIFI=0 CONFIG_ZF_BLUETOOTH=0 CONFIG_ZF_SETTINGS_SAVE=0)
elseif(ZF_TEST_BOARD STREQUAL "pico_w_board")
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_RP2040 ZF_BOARD_MODEL=ZF_BOARD_PICO_W
    CONFIG_ZF_WIFI=1 CONFIG_ZF_BLUETOOTH=0 CONFIG_ZF_SETTINGS_SAVE=0)
elseif(ZF_TEST_BOARD STREQUAL "ble_only_board")
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_ESP32S3 ZF_BOARD_MODEL=ZF_BOARD_DEVKITC
    CONFIG_ZF_WIFI=0 CONFIG_ZF_BLUETOOTH=1 CONFIG_ZF_SETTINGS_SAVE=1)
else()
  message(FATAL_ERROR "Unknown board test: ${ZF_TEST_BOARD}")
endif()
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
