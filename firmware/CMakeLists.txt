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
if(NOT CONFIG_ZF_USB_HID)
  message(FATAL_ERROR "Firmware needs the USB HID management link: enable CONFIG_ZF_USB_HID")
endif()
if(CONFIG_SHELL_BACKEND_TELNET)
  message(FATAL_ERROR "Plaintext network shells are not supported; use CONFIG_ZF_SSH_SHELL")
endif()
if(CONFIG_ZF_SSH_SHELL)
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
  target_sources(app PRIVATE src/transport/ssh_shell.c)
endif()
if(CONFIG_ZF_UART_SHELL)
  target_sources(app PRIVATE src/transport/uart_shell.c)
endif()
# Kconfig symbols are the only firmware module switches.
if(CONFIG_ZF_STORAGE_BENCHMARK)
  target_compile_definitions(app PRIVATE
    ZF_BENCHMARK_CHUNK_SIZE=${CONFIG_ZF_STORAGE_BENCHMARK_CHUNK_SIZE})
  if(CONFIG_SDHC)
    target_compile_definitions(app PRIVATE ZF_BENCHMARK_BUFFER_ALIGNMENT=${CONFIG_SDHC_BUFFER_ALIGNMENT})
  endif()
endif()
if(CONFIG_SOC_FAMILY_RPI_PICO)
  # Report 1 identity: MCU 1 RP2040 or 2 RP2350. Report 2 monitor UART pins are read from the
  # console devicetree pinctrl in board.c.
  if(CONFIG_SOC_RP2040)
    set(zf_mcu ZF_MCU_RP2040)
  else()
    set(zf_mcu ZF_MCU_RP2350)
  endif()
  if(CONFIG_BOARD_RPI_PICO_RP2040_W)
    set(zf_board ZF_BOARD_PICO_W)
  elseif(CONFIG_BOARD_RPI_PICO2_RP2350A_M33_W)
    set(zf_board ZF_BOARD_PICO2_W)
  elseif(CONFIG_BOARD_RPI_PICO2)
    set(zf_board ZF_BOARD_PICO2)
  else()
    set(zf_board ZF_BOARD_PICO)
  endif()
  if(CONFIG_ZF_PICO_NETWORK_RANDOM)
    set(zf_pico_rand ${ZEPHYR_HAL_RPI_PICO_MODULE_DIR}/src/rp2_common/pico_rand)
    target_sources(app PRIVATE src/drivers/random_rpi_pico.c ${zf_pico_rand}/rand.c)
    target_include_directories(app PRIVATE ${zf_pico_rand}/include
      ${ZEPHYR_HAL_RPI_PICO_MODULE_DIR}/src/common/pico_time/include)
    target_compile_definitions(app PRIVATE PICO_RAND_SEED_ENTROPY_SRC_BOARD_ID=0
      PICO_RAND_SEED_ENTROPY_SRC_RAM_HASH=0)
    # Map SDK state to Zephyr RAM and use timer waits for microsecond ROSC sampling, without SDK alarm pools.
    set_source_files_properties(${zf_pico_rand}/rand.c TARGET_DIRECTORY app PROPERTIES
      COMPILE_OPTIONS "-D__uninitialized_ram(name)=__attribute__((section(\".noinit\"))) name;-Dsleep_until=busy_wait_until")
    zephyr_syscall_header(${ZEPHYR_BASE}/include/zephyr/random/random.h)
  endif()
  target_sources(app PRIVATE src/platform/soc_rpi_pico.c)
  target_sources_ifdef(CONFIG_ZF_SDHC_RPI_PICO_PIO app PRIVATE src/drivers/sdhc_rpi_pico_pio.c
    src/drivers/sdio_codec.c)
elseif(CONFIG_SOC_FAMILY_STM32)
  if(NOT CONFIG_USE_DT_CODE_PARTITION OR CONFIG_BOOTLOADER_MCUBOOT)
    message(FATAL_ERROR "STM32 images boot directly from the code partition and reserve the settings sector")
  endif()
  if(CONFIG_BOARD_BLACKPILL_F411CE AND CONFIG_SOC_STM32F411XE)
    set(zf_mcu ZF_MCU_STM32F411)
    set(zf_board ZF_BOARD_BLACKPILL_F411CE)
  elseif(CONFIG_BOARD_NUCLEO_H753ZI AND CONFIG_SOC_STM32H753XX)
    set(zf_mcu ZF_MCU_STM32H753)
    set(zf_board ZF_BOARD_NUCLEO_H753ZI)
  else()
    message(FATAL_ERROR "Unsupported STM32 board")
  endif()
  set(zf_sysclk_max_profile 0u)
  target_sources(app PRIVATE src/platform/soc_stm32.c)
else()
  if(CONFIG_SOC_ESP32S3)
    set(zf_mcu ZF_MCU_ESP32S3)
    set(zf_board ZF_BOARD_DEVKITC)
  else()
    message(FATAL_ERROR "Unsupported Espressif SoC")
  endif()
  target_sources(app PRIVATE src/platform/soc_espressif.c)
endif()
if(DEFINED zf_sysclk_max_profile)
  target_compile_definitions(app PRIVATE ZF_SYSCLK_MAX_PROFILE=${zf_sysclk_max_profile})
endif()
if(CONFIG_ZF_BLUETOOTH OR CONFIG_SOC_FAMILY_STM32)
  target_sources(app PRIVATE src/transport/sha256.c)
endif()

target_sources_ifdef(CONFIG_ZF_WIFI app PRIVATE src/wifi/wifi_station.c src/wifi/wifi_driver.c
  src/wifi/wifi_policy.c src/wifi/wifi_scan_table.c)
target_sources_ifdef(CONFIG_ZF_BLUETOOTH app PRIVATE src/transport/ble_gatt.c src/transport/ble_auth.c)
target_compile_definitions(app PRIVATE ZF_MCU=${zf_mcu} ZF_BOARD_MODEL=${zf_board})

target_sources_ifdef(CONFIG_ZF_STORAGE app PRIVATE src/storage/storage_service.c src/storage/storage_media.c
  src/storage/storage_policy.c)
target_sources_ifdef(CONFIG_ZF_USB_MSC app PRIVATE src/transport/usb_msc.c)
target_sources_ifdef(CONFIG_ZF_STORAGE_BENCHMARK app PRIVATE src/benchmark/benchmark_engine.c
  src/benchmark/benchmark_service.c src/benchmark/benchmark_media.c)
target_sources(app PRIVATE
  src/app/main.c
  src/app/runtime.c
  src/platform/board.c
  src/management/control.c
  src/management/credential_stage.c
  src/protocol/report_codec.c
  src/management/report_builder.c
  src/settings/settings.c
  src/settings/settings_flash_read.c
  src/management/telemetry.c
  src/transport/usb_device.c)
target_sources_ifdef(CONFIG_ZF_SETTINGS_SAVE app PRIVATE src/settings/settings_flash_write.c)
target_sources_ifdef(CONFIG_ZF_LED app PRIVATE src/platform/led.c)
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
