cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(usb_publication)

if(NOT DEFINED ZF_TEST_STORAGE)
  set(ZF_TEST_STORAGE 1)
endif()
set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c ${ZF_ROOT}/src/usb/usb_device.c ${ZF_ROOT}/src/usb/usb_hid.c)
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_USB_PUBLICATION_TEST=1 CONFIG_ZF_USB_HID=1
  CONFIG_ZF_STORAGE=${ZF_TEST_STORAGE} CONFIG_ZF_STORAGE_BENCHMARK=${ZF_TEST_STORAGE})
