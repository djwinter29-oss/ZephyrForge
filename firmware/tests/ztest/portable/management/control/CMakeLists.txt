cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(control_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../..)
foreach(option STORAGE MSC BENCHMARK)
  if(NOT DEFINED ZF_TEST_${option})
    set(ZF_TEST_${option} 1)
  endif()
endforeach()
if(NOT DEFINED ZF_TEST_SPI)
  set(ZF_TEST_SPI 0)
endif()
target_sources(app PRIVATE control.c control_fakes.c
  ../../fakes/settings_flash_fake.c ../../fakes/settings_work_fake.c
  ${ZF_ROOT}/src/management/control.c
  ${ZF_ROOT}/src/protocol/report_codec.c
  ${ZF_ROOT}/src/platform/settings.c)
set_property(SOURCE ${ZF_ROOT}/src/platform/settings.c APPEND PROPERTY COMPILE_DEFINITIONS
  flash_area_open=zf_test_settings_area_open flash_area_read=zf_test_settings_area_read
  flash_area_erase=zf_test_settings_area_erase flash_area_write=zf_test_settings_area_write
  flash_area_align=zf_test_settings_area_align z_impl_flash_get_page_info_by_offs=zf_test_settings_page_info)
set_property(SOURCE ${ZF_ROOT}/src/management/control.c APPEND PROPERTY COMPILE_DEFINITIONS
  k_work_queue_start=zf_test_settings_queue_start k_work_submit_to_queue=zf_test_settings_queue_submit
  zf_settings_save=zf_test_settings_save)
target_include_directories(app PRIVATE ${ZF_ROOT}/src ${CMAKE_CURRENT_LIST_DIR}/../..)
target_compile_definitions(app PRIVATE ZF_MCU=ZF_MCU_ESP32S3 ZF_BOARD_MODEL=ZF_BOARD_DEVKITC
  CONFIG_ZF_LED=1 CONFIG_ZF_WIFI=1 CONFIG_ZF_BLUETOOTH=1
  CONFIG_ZF_STORAGE=${ZF_TEST_STORAGE} CONFIG_ZF_USB_MSC=${ZF_TEST_MSC}
  CONFIG_ZF_STORAGE_BENCHMARK=${ZF_TEST_BENCHMARK} CONFIG_SPI_SDHC=${ZF_TEST_SPI})
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
