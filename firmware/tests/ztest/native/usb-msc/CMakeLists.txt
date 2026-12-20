cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(usb_msc_proxy)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c ${ZF_ROOT}/src/usb/usb_msc.c)
target_include_directories(app PRIVATE ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_USB_MSC=1 CONFIG_ZF_USB_HID=1 CONFIG_ZF_STORAGE=1
  CONFIG_ZF_USB_RECONNECT_TEST=1)
