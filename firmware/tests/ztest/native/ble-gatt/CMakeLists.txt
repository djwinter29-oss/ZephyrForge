cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ble_gatt_integration)

set(ZF_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../)
target_sources(app PRIVATE main.c ${ZF_ROOT}/src/bluetooth/ble_gatt.c)
target_include_directories(app PRIVATE include ${ZF_ROOT}/src)
target_compile_definitions(app PRIVATE CONFIG_ZF_BLE_GATT_TEST=1 CONFIG_ZF_BLUETOOTH=1
  CONFIG_ZF_STORAGE_BENCHMARK=1 CONFIG_ZF_BLE_DEVICE_NAME_PREFIX=\"ForgeNode\"
  "CONFIG_ZF_BLE_MANUFACTURER_NAME=\"Example Devices\"" "CONFIG_ZF_BLE_MODEL_NUMBER=\"Field Sensor\"")
