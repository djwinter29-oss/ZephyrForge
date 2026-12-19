cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(board_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../..)
target_sources(app PRIVATE ${ZF_TEST_BOARD}.c board_fakes.c
  ../../fakes/settings_flash_fake.c ../../fakes/settings_work_fake.c
  ${ZF_ROOT}/src/management/control.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/platform/settings.c)
set_property(SOURCE ${ZF_ROOT}/src/platform/settings.c APPEND PROPERTY COMPILE_DEFINITIONS
  flash_area_open=zf_test_settings_area_open flash_area_read=zf_test_settings_area_read
  flash_area_erase=zf_test_settings_area_erase flash_area_write=zf_test_settings_area_write
  flash_area_align=zf_test_settings_area_align z_impl_flash_get_page_info_by_offs=zf_test_settings_page_info)
set_property(SOURCE ${ZF_ROOT}/src/management/control.c APPEND PROPERTY COMPILE_DEFINITIONS
  k_work_queue_start=zf_test_settings_queue_start k_work_submit_to_queue=zf_test_settings_queue_submit)
target_include_directories(app PRIVATE ${ZF_ROOT}/src ${CMAKE_CURRENT_LIST_DIR}/../..)
target_compile_definitions(app PRIVATE CONFIG_ZF_LED=0 CONFIG_ZF_STORAGE=0
  CONFIG_ZF_USB_MSC=0 CONFIG_ZF_STORAGE_BENCHMARK=0)
if(ZF_TEST_BOARD STREQUAL "pico_board")
  target_sources(app PRIVATE ${ZF_ROOT}/src/wifi/wifi_station.c ${ZF_ROOT}/src/wifi/wifi_station_settings.c
    ${ZF_ROOT}/src/wifi/wifi_station_disabled.c)
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_RP2040 ZF_BOARD_MODEL=ZF_BOARD_PICO
    CONFIG_ZF_WIFI=0 CONFIG_ZF_BLUETOOTH=0)
elseif(ZF_TEST_BOARD STREQUAL "pico_w_board")
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_RP2040 ZF_BOARD_MODEL=ZF_BOARD_PICO_W
    CONFIG_ZF_WIFI=1 CONFIG_ZF_BLUETOOTH=0)
elseif(ZF_TEST_BOARD STREQUAL "ble_only_board")
  target_sources(app PRIVATE ${ZF_ROOT}/src/wifi/wifi_station.c ${ZF_ROOT}/src/wifi/wifi_station_settings.c
    ${ZF_ROOT}/src/wifi/wifi_station_disabled.c)
  target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_ESP32S3 ZF_BOARD_MODEL=ZF_BOARD_DEVKITC
    CONFIG_ZF_WIFI=0 CONFIG_ZF_BLUETOOTH=1)
else()
  message(FATAL_ERROR "Unknown board test: ${ZF_TEST_BOARD}")
endif()
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
