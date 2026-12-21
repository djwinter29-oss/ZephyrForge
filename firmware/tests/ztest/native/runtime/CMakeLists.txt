cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(runtime_integration)
set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c espressif.c
  ${ZF_ROOT}/src/app/runtime.c
  ${ZF_ROOT}/src/platform/soc/espressif/soc.c
  ${ZF_ROOT}/src/settings/settings.c
  ${ZF_ROOT}/src/wifi/wifi_station.c
  ${ZF_ROOT}/src/wifi/wifi_station_settings.c
  ${ZF_ROOT}/src/wifi/wifi_station_disabled.c
  ${ZF_ROOT}/src/management/control.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/storage/storage_service.c
  ${ZF_ROOT}/src/storage/storage_worker.c
  ${ZF_ROOT}/src/storage/storage_gpio.c
  ${ZF_ROOT}/src/storage/storage_export.c
  ${ZF_ROOT}/src/storage/storage_policy.c)
target_include_directories(app PRIVATE include ${ZF_ROOT}/src ${ZEPHYR_BASE}/subsys/sd)
target_compile_definitions(app PRIVATE CONFIG_ZF_STORAGE=1
  CONFIG_ZF_USB_MSC=1 CONFIG_ZF_USB_HID=1 CONFIG_ZF_STORAGE_BENCHMARK=0
  CONFIG_ZF_WIFI=0 CONFIG_ZF_BLUETOOTH=0 CONFIG_ZF_LED=0
  ZF_MCU=ZF_MCU_ESP32S3 ZF_BOARD_MODEL=ZF_BOARD_DEVKITC)
set_source_files_properties(${ZF_ROOT}/src/settings/settings.c PROPERTIES
  COMPILE_DEFINITIONS "flash_area_open=zf_test_flash_open;flash_area_erase=zf_test_flash_erase;flash_area_write=zf_test_flash_write;flash_area_read=zf_test_flash_read;flash_area_align=zf_test_flash_align")
