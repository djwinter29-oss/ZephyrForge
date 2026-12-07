#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong
set -euo pipefail

case "$STORAGE" in
  sdmmc|sd-spi|none) ;;
  *) printf 'Error: STORAGE must be sdmmc, sd-spi or none.\n' >&2; exit 1 ;;
esac
board="${BOARD:-esp32s3}"
config="$FIRMWARE_BUILD/zephyr/.config"
enabled() {
  grep -Eq "^CONFIG_$1=(y|m)$" "$config"
}
require_enabled() {
  if ! enabled "$1"; then
    printf 'Error: %s %s packaging requires CONFIG_%s.\n' "$board" "$STORAGE" "$1" >&2
    exit 1
  fi
}
require_disabled() {
  if enabled "$1"; then
    printf 'Error: %s %s packaging must not include CONFIG_%s.\n' "$board" "$STORAGE" "$1" >&2
    exit 1
  fi
}
require_runner_option() {
  if ! grep -Eq "^[[:space:]]+- $1$" "$FIRMWARE_BUILD/zephyr/runners.yaml"; then
    printf 'Error: release flashing requires runner option %s.\n' "$1" >&2
    exit 1
  fi
}
case "$board" in
  esp32s3)
    target=esp32s3_devkitc/esp32s3/procpu
    for expected in 'CONFIG_ESP_SIMPLE_BOOT=y' 'CONFIG_FLASH_SIZE=16777216' \
      "CONFIG_BOARD_TARGET=\"$target\""; do
      if ! grep -Fxq "$expected" "$FIRMWARE_BUILD/zephyr/.config"; then
        printf 'Error: N16R8 simple-boot packaging requires %s.\n' "$expected" >&2
        exit 1
      fi
    done
    for expected in --esp-app-address=0x0 --esp-flash-mode=dio \
      --esp-flash-freq=80m --esp-flash-size=16MB; do
      require_runner_option "$expected"
    done
    image=zephyr.bin
    components=(zephyr modules/hal/espressif modules/crypto/mbedtls) ;;
  esp32c6)
    if [[ "$STORAGE" == sdmmc ]]; then
      printf 'Error: ESP32-C6 supports SD over SPI or no storage, not native SDMMC.\n' >&2
      exit 1
    fi
    target=esp32c6_devkitc/esp32c6/hpcore
    if ! grep -Fxq "CONFIG_BOARD_TARGET=\"$target\"" "$FIRMWARE_BUILD/zephyr/.config"; then
      printf 'Error: ESP32-C6 packaging requires board target %s.\n' "$target" >&2
      exit 1
    fi
    for expected in 'CONFIG_ESP_SIMPLE_BOOT=y' 'CONFIG_FLASH_SIZE=8388608'; do
      if ! grep -Fxq "$expected" "$FIRMWARE_BUILD/zephyr/.config"; then
        printf 'Error: ESP32-C6 release packaging requires %s.\n' "$expected" >&2
        exit 1
      fi
    done
    for expected in --esp-app-address=0x0 --esp-flash-mode=dio \
      --esp-flash-freq=80m --esp-flash-size=8MB; do
      require_runner_option "$expected"
    done
    image=zephyr.bin
    components=(zephyr modules/hal/espressif modules/crypto/mbedtls) ;;
  pico) target=rpi_pico/rp2040 ;;
  pico_w) target=rpi_pico/rp2040/w ;;
  pico2) target=rpi_pico2/rp2350a/m33 ;;
  pico2_w) target=rpi_pico2/rp2350a/m33/w ;;
  blackpill_f411ce) target=blackpill_f411ce/stm32f411xe; flash_size=512; code_size=0x60000 ;;
  nucleo_h753zi) target=nucleo_h753zi/stm32h753xx; flash_size=2048; code_size=0x1e0000 ;;
  *) printf 'Error: unsupported BOARD: %s.\n' "$board" >&2; exit 1 ;;
esac
if [[ "$board" == blackpill_f411ce || "$board" == nucleo_h753zi ]]; then
  for expected in "CONFIG_BOARD_TARGET=\"$target\"" "CONFIG_FLASH_SIZE=$flash_size" \
    'CONFIG_USE_DT_CODE_PARTITION=y' 'CONFIG_FLASH_LOAD_OFFSET=0x0' "CONFIG_FLASH_LOAD_SIZE=$code_size"; do
    if ! grep -Fxq "$expected" "$config"; then
      printf 'Error: %s packaging requires %s.\n' "$board" "$expected" >&2
      exit 1
    fi
  done
  require_enabled ZF_USB_HID
  for symbol in ZF_WIFI ZF_BLUETOOTH BOOTLOADER_MCUBOOT; do
    require_disabled "$symbol"
  done
  image=zephyr.bin
  components=(zephyr modules/hal/stm32 modules/hal/cmsis_6)
fi
if [[ "$board" == pico* ]]; then
  if ! grep -Fxq "CONFIG_BOARD_TARGET=\"$target\"" "$FIRMWARE_BUILD/zephyr/.config"; then
    printf 'Error: %s packaging requires board target %s.\n' "$board" "$target" >&2
    exit 1
  fi
  image=zephyr.uf2
  components=(zephyr modules/hal/rpi_pico modules/hal/cmsis_6)
  if [[ "$board" == pico_w || "$board" == pico2_w ]]; then
    components+=(modules/hal/infineon)
  fi
fi
case "$STORAGE" in
  none)
    for symbol in USBD_MSC_CLASS DISK_ACCESS DISK_DRIVER_SDMMC SDHC SDHC_ESP32 SPI_SDHC SDMMC_STM32 \
      ZF_SDHC_RPI_PICO_PIO FILE_SYSTEM FAT_FILESYSTEM_ELM FS_FATFS_EXFAT; do
      require_disabled "$symbol"
    done ;;
  sdmmc|sd-spi)
    for symbol in DISK_ACCESS DISK_DRIVER_SDMMC FILE_SYSTEM FAT_FILESYSTEM_ELM FS_FATFS_EXFAT; do
      require_enabled "$symbol"
    done
    if [[ "$STORAGE" == sdmmc ]]; then
      case "$board" in
        esp32s3) expected_driver=SDHC_ESP32 ;;
        pico|pico_w|pico2|pico2_w) expected_driver=ZF_SDHC_RPI_PICO_PIO ;;
        blackpill_f411ce|nucleo_h753zi) expected_driver=SDMMC_STM32 ;;
        esp32c6)
          printf 'Error: ESP32-C6 supports SD over SPI or no storage, not native SDMMC.\n' >&2
          exit 1 ;;
      esac
      require_enabled "$expected_driver"
      if [[ "$expected_driver" != SDMMC_STM32 ]]; then
        require_enabled SDHC
      fi
      require_disabled SPI_SDHC
    else
      require_enabled SDHC
      require_enabled SPI_SDHC
      require_disabled SDHC_ESP32
      require_disabled ZF_SDHC_RPI_PICO_PIO
      require_disabled SDMMC_STM32
    fi ;;
esac
build_identity="$FIRMWARE_BUILD/zephyrforge-build-info.txt"
if [[ ! -s "$build_identity" ]]; then
  printf 'Error: missing build identity snapshot: %s.\n' "$build_identity" >&2
  exit 1
fi
build_value() {
  local value
  value="$(sed -n "s/^$1=//p" "$build_identity")"
  if [[ -z "$value" ]]; then
    printf 'Error: build identity is missing %s.\n' "$1" >&2
    exit 1
  fi
  printf '%s' "$value"
}
firmware_version="$(build_value FIRMWARE_VERSION)"
source_commit="$(build_value SOURCE_COMMIT)"
source_dirty="$(build_value SOURCE_DIRTY)"
build_board="$(build_value BOARD)"
build_target="$(build_value TARGET)"
build_storage="$(build_value STORAGE)"
image_hash="$(build_value IMAGE_SHA256)"
elf_hash="$(build_value ELF_SHA256)"
manifest_hash="$(build_value WEST_MANIFEST_SHA256)"
config_hash="$(build_value CONFIG_SHA256)"
devicetree_hash="$(build_value DEVICETREE_SHA256)"
python_lock_hash="$(build_value PYTHON_TOOLING_LOCK_SHA256)"
patch_set_hash="$(build_value PATCH_SET_SHA256)"
dependency_inputs_hash="$(build_value DEPENDENCY_INPUTS_SHA256)"
requirements_hash="$(build_value REQUIREMENTS_LOCK_SHA256)"
release_inputs_verified="$(build_value RELEASE_INPUTS_VERIFIED)"
compiler="$(build_value COMPILER)"
compiler_version="$(build_value COMPILER_VERSION)"
west_version="$(build_value WEST_VERSION)"
sdk_version="$(build_value SDK_VERSION)"
version_helper="$(cd "$(dirname "${BASH_SOURCE[0]}")/../firmware" && pwd)/release-version.sh"
if ! bash "$version_helper" "v$firmware_version" >/dev/null 2>&1; then
  printf 'Error: unsupported firmware version in build identity snapshot: %s.\n' "$build_identity" >&2
  exit 1
fi
if [[ ! "$source_commit" =~ ^[0-9a-f]{40}$ || "$source_dirty" != true && "$source_dirty" != false ||
  ! "$image_hash" =~ ^[0-9a-f]{64}$ || ! "$elf_hash" =~ ^[0-9a-f]{64}$ ||
  ! "$manifest_hash" =~ ^[0-9a-f]{64}$ || ! "$config_hash" =~ ^[0-9a-f]{64}$ ||
  ! "$devicetree_hash" =~ ^[0-9a-f]{64}$ || ! "$python_lock_hash" =~ ^[0-9a-f]{64}$ ||
  ! "$patch_set_hash" =~ ^[0-9a-f]{64}$ || ! "$dependency_inputs_hash" =~ ^[0-9a-f]{64}$ ||
  ! "$requirements_hash" =~ ^[0-9a-f]{64}$ ||
  "$release_inputs_verified" != true && "$release_inputs_verified" != false ||
  -z "$compiler_version" || -z "$west_version" ||
  -z "$sdk_version" ]]; then
  printf 'Error: malformed build identity snapshot: %s.\n' "$build_identity" >&2
  exit 1
fi
release_build=false
if [[ "${ZEPHYRFORGE_RELEASE_BUILD:-0}" == 1 ||
  "${GITHUB_REF_TYPE:-}" == tag && "${GITHUB_EVENT_NAME:-}" == push ]]; then
  release_build=true
  if [[ "$source_dirty" != false || "$release_inputs_verified" != true ||
    "$(git -C zephyrforge rev-parse HEAD)" != "$source_commit" ||
    -n "$(git -C zephyrforge status --porcelain)" ]]; then
    printf 'Error: release packages require clean matching source and verified release inputs.\n' >&2
    exit 1
  fi
fi
if [[ "$build_board" != "$board" || "$build_target" != "$target" || "$build_storage" != "$STORAGE" ]]; then
  printf 'Error: build identity does not match BOARD=%s STORAGE=%s.\n' "$board" "$STORAGE" >&2
  exit 1
fi
actual_image_hash="$(sha256sum "$FIRMWARE_BUILD/zephyr/$image" | awk '{print $1}')"
if [[ "$actual_image_hash" != "$image_hash" ]]; then
  printf 'Error: firmware image does not match build identity snapshot: %s.\n' "$build_identity" >&2
  exit 1
fi
actual_elf_hash="$(sha256sum "$FIRMWARE_BUILD/zephyr/zephyr.elf" | awk '{print $1}')"
if [[ "$actual_elf_hash" != "$elf_hash" ]]; then
  printf 'Error: firmware ELF does not match build identity snapshot: %s.\n' "$build_identity" >&2
  exit 1
fi
for input in \
  "$FIRMWARE_BUILD/west-manifest.yml:$manifest_hash" \
  "$FIRMWARE_BUILD/zephyr/.config:$config_hash" \
  "$FIRMWARE_BUILD/zephyr/zephyr.dts:$devicetree_hash" \
  "$FIRMWARE_BUILD/python-tooling.lock:$python_lock_hash" \
  "$FIRMWARE_BUILD/dependency-inputs.json:$dependency_inputs_hash" \
  "zephyrforge/tools/firmware/requirements.lock:$requirements_hash"; do
  path="${input%:*}"
  expected="${input##*:}"
  if [[ ! -s "$path" || "$(sha256sum "$path" | awk '{print $1}')" != "$expected" ]]; then
    printf 'Error: build input does not match build identity snapshot: %s.\n' "$path" >&2
    exit 1
  fi
done
if [[ "$board" == pico_w || "$board" == pico2_w ]]; then
  radio_firmware_hash="$(build_value RADIO_FIRMWARE_SHA256)"
  radio_clm_hash="$(build_value RADIO_CLM_SHA256)"
  if [[ ! "$radio_firmware_hash" =~ ^[0-9a-f]{64}$ || ! "$radio_clm_hash" =~ ^[0-9a-f]{64}$ ]]; then
    printf 'Error: malformed radio hashes in build identity snapshot: %s.\n' "$build_identity" >&2
    exit 1
  fi
fi
package_root=zephyrforge/build
package="$package_root/firmware-package"
mkdir -p "$package_root"
staging="$(mktemp -d "$package_root/.firmware-package.XXXXXX")"
trap 'rm -rf "$staging"' EXIT
cp zephyrforge/LICENSE "$staging/LICENSE"
cp "$FIRMWARE_BUILD/zephyr/$image" "$FIRMWARE_BUILD/zephyr/zephyr.elf" "$staging/"
mkdir -p "$staging/build-inputs"
cp "$FIRMWARE_BUILD/west-manifest.yml" "$FIRMWARE_BUILD/python-tooling.lock" "$staging/build-inputs/"
cp "$FIRMWARE_BUILD/zephyr/.config" "$staging/build-inputs/zephyr.config"
cp "$FIRMWARE_BUILD/zephyr/zephyr.dts" "$staging/build-inputs/zephyr.dts"
cp "$build_identity" "$staging/build-inputs/BUILD-RECEIPT.txt"
cp "$FIRMWARE_BUILD/dependency-inputs.json" zephyrforge/tools/firmware/requirements.lock "$staging/build-inputs/"
inventory_args=(--inputs "$FIRMWARE_BUILD/dependency-inputs.json" --workspace "$PWD"
  --board "$board" --storage "$STORAGE" --config "$config"
  --sdk "$(dirname "$(dirname "$(dirname "$compiler")")")"
  --toolchain "$(basename "$(dirname "$(dirname "$compiler")")")"
  --output "$staging/build-inputs/component-inventory.json" --licenses "$staging/licenses")
if "$release_build"; then
  inventory_args+=(--strict)
fi
python3 "$(dirname "${BASH_SOURCE[0]}")/component-inventory.py" "${inventory_args[@]}"
for component in "${components[@]}"; do
  find "$component" -name .git -prune -o -type f \
    \( -iname 'license*' -o -iname 'copying*' -o -iname 'notice*' \
       -o -iname 'copyright*' -o -iname '*third*notice*' \) -print0 |
  while IFS= read -r -d '' source; do
    destination="$staging/licenses/$source"
    mkdir -p "$(dirname "$destination")"
    cp "$source" "$destination"
  done
done
mkdir -p "$staging/licenses"
sed -n '1,/\*\//p' modules/fs/fatfs/ff.c > "$staging/licenses/fatfs-LICENSE"
{
  printf 'Firmware version: %s\n' "$firmware_version"
  printf 'Source commit: %s\nSource tree dirty: %s\n' "$source_commit" "$source_dirty"
  printf 'Storage image: %s\n' "$STORAGE"
  printf '%s SHA-256: %s\nzephyr.elf SHA-256: %s\n' "$image" "$image_hash" "$elf_hash"
  printf 'West manifest SHA-256: %s\nGenerated .config SHA-256: %s\n' "$manifest_hash" "$config_hash"
  printf 'Generated zephyr.dts SHA-256: %s\nPython tooling lock SHA-256: %s\n' \
    "$devicetree_hash" "$python_lock_hash"
  printf 'Zephyr patch set SHA-256: %s\nCompiler: %s\nwest: %s\nZephyr SDK: %s\n' \
    "$patch_set_hash" "$compiler_version" "$west_version" "$sdk_version"
  printf 'Dependency inputs SHA-256: %s\nRequirements lock SHA-256: %s\nRelease inputs verified: %s\n' \
    "$dependency_inputs_hash" "$requirements_hash" "$release_inputs_verified"
  if [[ "$board" == esp32s3 ]]; then
    printf 'Board: esp32s3_devkitc/esp32s3/procpu\nModule: ESP32-S3-WROOM-1-N16R8\n'
  elif [[ "$board" == esp32c6 ]]; then
    printf 'Board: esp32c6_devkitc/esp32c6/hpcore\nModule: ESP32-C6-WROOM-1U-N8\n'
    printf 'Management: authenticated BLE; USB Serial/JTAG is console/flashing only.\n'
    printf 'Provisioning: BLE requires a Control key already present in saved settings.\n'
  else
    printf 'Board: %s\n' "$target"
    if [[ "$board" == pico_w || "$board" == pico2_w ]]; then
      printf 'Radio: CYW43439 Wi-Fi only; Bluetooth transport is unsupported.\n'
      printf 'CYW43439 Wi-Fi firmware SHA-256: %s\nCYW43439 CLM blob SHA-256: %s\n' \
        "$radio_firmware_hash" "$radio_clm_hash"
    fi
  fi
  printf 'Dependency license notices are collected from available upstream license files.\n'
  printf 'The collected inventory is not a completeness certification.\n'
  printf 'Software build only; not flashed or hardware-qualified. SD testing is deferred.\n'
} > "$staging/BUILD-INFO.txt"
previous=""
if [[ -e "$package" ]]; then
  previous="$(mktemp -d "$package_root/.firmware-package.previous.XXXXXX")"
  rmdir "$previous"
  mv "$package" "$previous"
fi
if ! mv "$staging" "$package"; then
  if [[ -n "$previous" && -e "$previous" ]]; then
    mv "$previous" "$package"
  fi
  printf 'Error: could not install staged firmware package at %s.\n' "$package" >&2
  exit 1
fi
trap - EXIT
if [[ -n "$previous" && -e "$previous" ]]; then
  rm -rf "$previous"
fi
