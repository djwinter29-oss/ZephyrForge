cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(report_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../..)
foreach(option STORAGE MSC BENCHMARK)
  if(NOT DEFINED ZF_TEST_${option})
    set(ZF_TEST_${option} 1)
  endif()
endforeach()
if(NOT DEFINED ZF_TEST_SPI)
  set(ZF_TEST_SPI 0)
endif()
if(ZF_TEST_WIFI_DISABLED)
  set(ZF_TEST_WIFI 0)
  set(ZF_TEST_SOURCE report_builder_wifi_disabled.c)
  target_sources(app PRIVATE ${ZF_ROOT}/src/wifi/wifi_station.c ${ZF_ROOT}/src/wifi/wifi_station_settings.c
    ${ZF_ROOT}/src/wifi/wifi_station_disabled.c)
else()
  set(ZF_TEST_WIFI 1)
  set(ZF_TEST_SOURCE report_builder.c)
endif()
target_sources(app PRIVATE ${ZF_TEST_SOURCE}
  ${ZF_ROOT}/src/management/report_builder.c
  ${ZF_ROOT}/src/protocol/report_codec.c)
target_include_directories(app PRIVATE include ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_ESP32S3 ZF_BOARD_MODEL=ZF_BOARD_DEVKITC
  CONFIG_ZF_LED=1 CONFIG_ZF_WIFI=${ZF_TEST_WIFI} CONFIG_ZF_BLUETOOTH=1
  CONFIG_ZF_STORAGE=${ZF_TEST_STORAGE} CONFIG_ZF_USB_MSC=${ZF_TEST_MSC}
  CONFIG_ZF_STORAGE_BENCHMARK=${ZF_TEST_BENCHMARK} CONFIG_SPI_SDHC=${ZF_TEST_SPI})
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
