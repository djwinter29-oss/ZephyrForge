cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(wifi_recovery)
set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c ${ZF_ROOT}/src/wifi/wifi_station.c
  ${ZF_ROOT}/src/wifi/wifi_station_settings.c
  ${ZF_ROOT}/src/wifi/wifi_station_service.c
  ${ZF_ROOT}/src/wifi/wifi_station_worker.c
  ${ZF_ROOT}/src/wifi/wifi_driver.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/wifi/wifi_scan_table.c)
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_WIFI=1 CONFIG_ZF_BLUETOOTH=1
  net_if_get_first_wifi=zf_test_wifi_iface CONFIG_WIFI_AIROC=1)
