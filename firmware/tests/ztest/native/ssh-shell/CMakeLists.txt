cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ssh_shell_integration)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c)
target_include_directories(app PRIVATE ${ZF_ROOT}/src "${PROJECT_BINARY_DIR}/include/generated"
  ${ZEPHYR_BASE}/subsys/net/lib/ssh)
target_compile_definitions(app PRIVATE CONFIG_ZF_SSH_SHELL=1
  net_if_get_first_wifi=net_if_get_default)
generate_inc_file_for_target(app "${CMAKE_CURRENT_SOURCE_DIR}/authorized.pem"
  "${PROJECT_BINARY_DIR}/include/generated/zf_ssh_authorized_key.inc")
