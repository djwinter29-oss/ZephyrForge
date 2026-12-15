cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(portable_unit_tests)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE benchmark/benchmark_engine.c ${ZF_ROOT}/src/benchmark/benchmark_engine.c)
if(NOT ZF_TEST_BENCHMARK_ONLY)
  target_sources(app PRIVATE wifi/wifi_policy.c wifi/wifi_scan_table.c management/credential_stage.c
    transport/sha256.c transport/ble_auth.c drivers/sdio_codec.c protocol/report_codec.c
    storage/storage_policy.c settings/settings.c
    ${ZF_ROOT}/src/wifi/wifi_policy.c
    ${ZF_ROOT}/src/wifi/wifi_scan_table.c
    ${ZF_ROOT}/src/management/credential_stage.c
    ${ZF_ROOT}/src/drivers/sdio_codec.c
    ${ZF_ROOT}/src/protocol/report_codec.c
    ${ZF_ROOT}/src/storage/storage_policy.c
    ${ZF_ROOT}/src/settings/settings.c
    ${ZF_ROOT}/src/transport/sha256.c
    ${ZF_ROOT}/src/transport/ble_auth.c)
endif()
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_SETTINGS_SAVE=1)
set_target_properties(app PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

if(DEFINED ZF_TEST_BENCHMARK_CHUNK_SIZE)
  target_compile_definitions(app PRIVATE ZF_BENCHMARK_CHUNK_SIZE=${ZF_TEST_BENCHMARK_CHUNK_SIZE})
endif()
if(DEFINED ZF_TEST_BENCHMARK_BUFFER_ALIGNMENT)
  target_compile_definitions(app PRIVATE ZF_BENCHMARK_BUFFER_ALIGNMENT=${ZF_TEST_BENCHMARK_BUFFER_ALIGNMENT})
endif()
