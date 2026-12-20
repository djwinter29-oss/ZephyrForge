cmake_minimum_required(VERSION 3.20.0)
if(ZF_TEST_WIFI_DRIVER)
  set(EXTRA_CONF_FILE ${CMAKE_CURRENT_LIST_DIR}/driver.conf)
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(wifi_esp32_lifecycle)
set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE ${ZF_ROOT}/src/wifi/wifi_driver.c)
if(ZF_TEST_WIFI_DRIVER)
  target_sources(app PRIVATE driver.c)
  if(ZF_TEST_WIFI_AIROC)
    target_compile_definitions(app PRIVATE CONFIG_WIFI_AIROC=1)
  endif()
else()
  target_sources(app PRIVATE main.c ${ZF_ROOT}/src/wifi/wifi_station.c
    ${ZF_ROOT}/src/wifi/wifi_station_settings.c
    ${ZF_ROOT}/src/wifi/wifi_station_service.c
    ${ZF_ROOT}/src/wifi/wifi_station_worker.c
    ${ZF_ROOT}/src/protocol/report_codec.c
    ${ZF_ROOT}/src/wifi/wifi_scan_table.c)
endif()
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_WIFI=1 CONFIG_ZF_BLUETOOTH=1
  net_if_get_first_wifi=zf_test_wifi_iface)
