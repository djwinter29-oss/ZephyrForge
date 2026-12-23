cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zephyrforge)
if(NOT CONFIG_ZF_STORAGE AND
   (CONFIG_USBD_MSC_CLASS OR CONFIG_DISK_ACCESS OR CONFIG_DISK_DRIVER_SDMMC OR CONFIG_FILE_SYSTEM OR
    CONFIG_FAT_FILESYSTEM_ELM OR CONFIG_FS_FATFS_EXFAT OR CONFIG_SDHC OR CONFIG_SPI_SDHC OR
    CONFIG_ZF_SDHC_RPI_PICO_PIO OR CONFIG_SDMMC_STM32))
  message(FATAL_ERROR
    "SD storage subsystems are owned by CONFIG_ZF_STORAGE; partial storage configuration is not supported")
endif()
if(CONFIG_FS_FATFS_MOUNT_MKFS OR CONFIG_FS_FATFS_MKFS)
  message(FATAL_ERROR "ZephyrForge never formats SD cards; disable FAT mkfs support")
endif()
if(CONFIG_WIFI_NM_WPA_SUPPLICANT AND CONFIG_CYW43439)
  message(FATAL_ERROR
    "Pinned CYW43439 WIFI5 HAL lacks the association interface required by Zephyr WPA supplicant")
endif()
if(NOT CONFIG_ZF_USB_HID)
  message(FATAL_ERROR "Firmware needs the USB HID management link: enable CONFIG_ZF_USB_HID")
endif()
if(CONFIG_SHELL_BACKEND_TELNET)
  message(FATAL_ERROR "Plaintext network shells are not supported; use CONFIG_ZF_SSH_SHELL")
endif()
if(CONFIG_SOC_SERIES_RP2040 AND NOT CONFIG_ZF_RP2040_EXPERIMENTAL_ENTROPY)
  message(FATAL_ERROR "RP2040 builds require the RP2040 entropy node")
endif()
if(CONFIG_ZF_RP2040_EXPERIMENTAL_ENTROPY AND
   (NOT CONFIG_XOSHIRO_RANDOM_GENERATOR OR NOT CONFIG_PSA_CSPRNG_GENERATOR))
  message(FATAL_ERROR "RP2040 entropy requires Xoshiro for ordinary randomness and PSA for secure random APIs")
endif()
if(CONFIG_ZF_SSH_SHELL)
  if(NOT CONFIG_ZF_SSH_KEY_PARTITION)
    message(FATAL_ERROR "SSH requires an ssh_partition in the board's flash layout")
  endif()
  if(CONFIG_SOC_SERIES_RP2040 AND CONFIG_ZF_STORAGE AND
     (NOT CONFIG_COMMON_LIBC_MALLOC OR CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE LESS 20480))
    message(FATAL_ERROR "RP2040 SSH with SD storage requires at least 20 KiB of libc heap")
  endif()
  if(CONFIG_SOC_SERIES_RP2040 AND CONFIG_ZF_STORAGE AND CONFIG_WIFI_AIROC)
    # AIROC uses one shared pool; leave its buffer size unchanged while reducing its total count.
    zephyr_compile_definitions(AIROC_WIFI_TX_PACKET_POOL_COUNT=8 AIROC_WIFI_RX_PACKET_POOL_COUNT=8)
  endif()
  if(CONFIG_NVS_INIT_BAD_MEMORY_REGION)
    message(FATAL_ERROR "SSH host-key storage must not automatically format corrupt NVS regions")
  endif()
  if(CONFIG_TEST_RANDOM_GENERATOR OR
     (CONFIG_WIFI_ESP32 AND NOT CONFIG_ESP32_WIFI_STA_POWER_SAVE_NONE))
    message(FATAL_ERROR "SSH requires production entropy and ESP32 Wi-Fi modem sleep disabled")
  endif()
  if(NOT IS_ABSOLUTE "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}" OR
     NOT EXISTS "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}")
    message(FATAL_ERROR "SSH requires an absolute CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE path to a PEM public key")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}")
  file(SIZE "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}" zf_ssh_public_key_size)
  if(zf_ssh_public_key_size GREATER 1024)
    message(FATAL_ERROR "SSH authorized public key exceeds 1024 bytes")
  endif()
  file(READ "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}" zf_ssh_public_key)
  if(NOT zf_ssh_public_key MATCHES "^-----BEGIN (RSA )?PUBLIC KEY-----" OR
     zf_ssh_public_key MATCHES "PRIVATE KEY")
    message(FATAL_ERROR "SSH authorized key must be a PEM public key, never a private key")
  endif()
  generate_inc_file_for_target(app "${CONFIG_ZF_SSH_AUTHORIZED_KEY_FILE}"
    "${PROJECT_BINARY_DIR}/include/generated/zf_ssh_authorized_key.inc")
  target_include_directories(app PRIVATE "${PROJECT_BINARY_DIR}/include/generated")
  target_sources(app PRIVATE src/shell/ssh_shell.c)
endif()
# Kconfig symbols are the only firmware module switches.
if(CONFIG_ZF_STORAGE_BENCHMARK)
  target_compile_definitions(app PRIVATE
    ZF_BENCHMARK_CHUNK_SIZE=${CONFIG_ZF_STORAGE_BENCHMARK_CHUNK_SIZE})
  if(CONFIG_SDHC)
    target_compile_definitions(app PRIVATE ZF_BENCHMARK_BUFFER_ALIGNMENT=${CONFIG_SDHC_BUFFER_ALIGNMENT})
  endif()
  if(CONFIG_SOC_SERIES_RP2040 AND CONFIG_ZF_SSH_SHELL)
    target_compile_definitions(app PRIVATE ZF_BENCHMARK_HEAP_BUFFER)
  endif()
endif()
add_subdirectory(src/platform)
if(CONFIG_SOC_FAMILY_RPI_PICO)
  if(CONFIG_ZF_RP2040_EXPERIMENTAL_ENTROPY)
    set(zf_pico_rand ${ZEPHYR_HAL_RPI_PICO_MODULE_DIR}/src/rp2_common/pico_rand)
    target_sources(app PRIVATE ${zf_pico_rand}/rand.c ${ZEPHYR_BASE}/drivers/entropy/entropy_rpi_pico.c)
    target_include_directories(app PRIVATE ${zf_pico_rand}/include
      ${ZEPHYR_HAL_RPI_PICO_MODULE_DIR}/src/common/pico_time/include)
    target_compile_definitions(app PRIVATE PICO_RAND_SEED_ENTROPY_SRC_BOARD_ID=0
      PICO_RAND_SEED_ENTROPY_SRC_RAM_HASH=0)
    # Map SDK state to Zephyr RAM and use timer waits for microsecond ROSC sampling, without SDK alarm pools.
    set_source_files_properties(${zf_pico_rand}/rand.c TARGET_DIRECTORY app PROPERTIES
      COMPILE_OPTIONS "-D__uninitialized_ram(name)=__attribute__((section(\".noinit\"))) name;-Dsleep_until=busy_wait_until")
    zephyr_syscall_header(${ZEPHYR_BASE}/include/zephyr/random/random.h)
  endif()
  target_sources_ifdef(CONFIG_ZF_SDHC_RPI_PICO_PIO app PRIVATE
    src/drivers/sdhc/rpi_pico_pio/sdhc_rpi_pico_pio.c
    src/drivers/sdhc/rpi_pico_pio/sdio_codec.c)
endif()

target_sources(app PRIVATE src/settings/settings.c
  src/wifi/wifi_station.c src/wifi/wifi_station_settings.c
  src/wifi/wifi_station_disabled.c)
target_sources_ifdef(CONFIG_ZF_WIFI app PRIVATE src/wifi/wifi_driver.c src/wifi/wifi_scan_table.c
  src/wifi/wifi_station_service.c src/wifi/wifi_station_worker.c)
target_sources_ifdef(CONFIG_ZF_BLUETOOTH app PRIVATE src/bluetooth/ble_gatt.c)
target_sources_ifdef(CONFIG_ZF_LED app PRIVATE src/led/led.c)
if(CONFIG_ZF_LED_RGB)
  target_sources(app PRIVATE src/led/rgb.c)
elseif(CONFIG_ZF_LED_CYW43)
  target_sources(app PRIVATE src/led/cyw43.c)
elseif(CONFIG_ZF_LED_GPIO)
  target_sources(app PRIVATE src/led/gpio.c)
endif()

target_sources_ifdef(CONFIG_ZF_STORAGE app PRIVATE src/storage/storage_service.c src/storage/storage_media.c
  src/storage/storage_policy.c src/storage/storage_worker.c src/storage/storage_gpio.c)
target_sources_ifdef(CONFIG_ZF_USB_MSC app PRIVATE src/storage/storage_export.c)
target_sources_ifdef(CONFIG_ZF_USB_MSC app PRIVATE src/usb/usb_msc.c)
target_sources_ifdef(CONFIG_ZF_STORAGE_BENCHMARK app PRIVATE src/benchmark/benchmark_engine.c
  src/benchmark/benchmark_service.c src/benchmark/benchmark_media.c)
target_sources(app PRIVATE
  src/app/main.c
  src/app/runtime.c
  src/management/control.c
  src/protocol/report_codec.c
  src/management/report_builder.c
  src/management/telemetry.c
  src/usb/usb_device.c
  src/usb/usb_hid.c)
target_include_directories(app PRIVATE src)
# Release builds pass the tag version; other builds use the development default.
if(NOT DEFINED ZEPHYRFORGE_VERSION)
  set(ZEPHYRFORGE_VERSION "$ENV{ZEPHYRFORGE_VERSION}")
endif()
if("${ZEPHYRFORGE_VERSION}" STREQUAL "")
  set(ZEPHYRFORGE_VERSION 0.1.0)
endif()
set(zf_version_component "(0|[1-9]|[1-9][0-9]|1[0-9][0-9]|2[0-4][0-9]|25[0-5])")
if(NOT "${ZEPHYRFORGE_VERSION}" MATCHES
   "^${zf_version_component}\\.${zf_version_component}\\.${zf_version_component}$")
  message(FATAL_ERROR
    "ZEPHYRFORGE_VERSION must be MAJOR.MINOR.PATCH with components from 0 to 255 and no leading zeros")
endif()
set(ZEPHYRFORGE_VERSION_MAJOR ${CMAKE_MATCH_1})
set(ZEPHYRFORGE_VERSION_MINOR ${CMAKE_MATCH_2})
set(ZEPHYRFORGE_VERSION_PATCH ${CMAKE_MATCH_3})
configure_file(src/app/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/zephyrforge/app/version.h @ONLY)
target_include_directories(app PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/zephyrforge)
