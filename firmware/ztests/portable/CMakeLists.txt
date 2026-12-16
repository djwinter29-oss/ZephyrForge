cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(portable_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE benchmark/benchmark_engine.c ${ZF_ROOT}/src/benchmark/benchmark_engine.c)
if(NOT ZF_TEST_BENCHMARK_ONLY)
  target_sources(app PRIVATE wifi/wifi_policy.c wifi/wifi_scan_table.c management/credential_stage.c
    transport/sha256.c drivers/sdio_codec.c protocol/report_codec.c
    storage/storage_policy.c settings/settings.c ../settings_work_fake.c
    ${ZF_ROOT}/src/wifi/wifi_policy.c
    ${ZF_ROOT}/src/wifi/wifi_scan_table.c
    ${ZF_ROOT}/src/management/credential_stage.c
    ${ZF_ROOT}/src/drivers/sdio_codec.c
    ${ZF_ROOT}/src/protocol/report_codec.c
    ${ZF_ROOT}/src/storage/storage_policy.c
    ${ZF_ROOT}/src/settings/settings.c
    ${ZF_ROOT}/src/transport/sha256.c)
  set_property(SOURCE ${ZF_ROOT}/src/settings/settings.c APPEND PROPERTY COMPILE_DEFINITIONS
    k_work_queue_start=zf_test_settings_queue_start k_work_submit_to_queue=zf_test_settings_queue_submit
    flash_area_open=zf_test_settings_area_open flash_area_read=zf_test_settings_area_read
    flash_area_erase=zf_test_settings_area_erase flash_area_write=zf_test_settings_area_write
    flash_area_align=zf_test_settings_area_align z_impl_flash_get_page_info_by_offs=zf_test_settings_page_info)
endif()
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

if(DEFINED ZF_TEST_BENCHMARK_CHUNK_SIZE)
  target_compile_definitions(app PRIVATE ZF_BENCHMARK_CHUNK_SIZE=${ZF_TEST_BENCHMARK_CHUNK_SIZE})
endif()
if(DEFINED ZF_TEST_BENCHMARK_BUFFER_ALIGNMENT)
  target_compile_definitions(app PRIVATE ZF_BENCHMARK_BUFFER_ALIGNMENT=${ZF_TEST_BENCHMARK_BUFFER_ALIGNMENT})
endif()
