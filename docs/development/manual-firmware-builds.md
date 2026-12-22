# Manual firmware builds

[Documentation](../README.md) / Development / Manual firmware builds

Use the [build wrapper](firmware-build.md) for standard images. This guide is for custom Zephyr configurations and
workspaces. Manual builds require the matching board configuration and overlays; they do not automatically run
all wrapper verification or produce the same release receipt.

## Manual workspace setup

Use a separate workspace when managing dependencies yourself or upgrading Zephyr; do not reset a checkout with
local dependency edits. The Linux example uses Python 3.12, Zephyr 4.5.0 and Zephyr SDK 1.0.1. Install Zephyr's
[host prerequisites](https://docs.zephyrproject.org/4.5.0/develop/getting_started/index.html), including CMake,
Ninja, the device-tree compiler, compiler utilities and Python venv support.

Run manual `west` commands from the workspace root with the application checkout named `zephyrforge`.
From outside this repository:

```sh
mkdir zephyrforge-workspace
cd zephyrforge-workspace
git clone https://github.com/djwinter29-oss/ZephyrForge zephyrforge
python3.12 zephyrforge/tools/devenv/setup.py
. zephyrforge/.venv/bin/activate
west init -l zephyrforge
west update --narrow -o=--depth=1
python zephyrforge/tools/devenv/setup.py --workspace .
```

For ESP32-S3, install the radio blobs and Xtensa toolchain:

```sh
west blobs fetch hal_espressif
west sdk install --version 1.0.1 --gnu-toolchains xtensa-espressif_esp32s3_zephyr-elf
```

For Pico or STM32, install the Arm toolchain instead:

```sh
west sdk install --version 1.0.1 --gnu-toolchains arm-zephyr-eabi
```

The development environment includes Espressif Python requirements for all targets. Pico and STM32 boards use
`arm-zephyr-eabi` and do not need Espressif blobs; W boards need the
[Infineon blobs](#raspberry-pi-pico-family). Radio blobs have their own licenses.
If SDK discovery fails, set `ZEPHYR_SDK_INSTALL_DIR` to the installed SDK directory.

Apply the project's patches before a manual target build:

```sh
bash zephyrforge/tools/firmware/internal/apply-zephyr-patches.sh "$(west list zephyr -f '{abspath}')"
```

For an existing checkout, put it at `zephyrforge-workspace/zephyrforge` or use a Linux symlink, then run
`west init -l zephyrforge` in the new workspace. Do not nest a second workspace inside an existing one.
The manifest pins Zephyr and imports only the required modules; do not substitute an unrelated Zephyr checkout.
When switching from a larger patch set, use a fresh Zephyr checkout. The patch script does not undo retired patches.

## Manual builds

A custom `west build` needs `firmware/prj.conf`, the board configuration and hardware overlays; Kconfig enables the
modules that hardware supports. Paths in `CONF_FILE` and `DTC_OVERLAY_FILE` are relative to `firmware/`:

- **ESP32-S3:** add `boards/esp32s3/board.conf`; overlays `boards/esp32s3/board.overlay` and, for storage,
  `boards/esp32s3/storage/sdmmc.overlay` or `boards/esp32s3/storage/sd_spi.overlay`.
  For SSH builds, pass `-DCONFIG_MBEDTLS_PSA_P256M_DRIVER_ENABLED=n` so SSH Curve25519 and Bluetooth P-256
  use the same software backend. The build wrapper sets this automatically.
- **Pico family:** overlays `boards/rpi_pico/board.overlay`, the matching `boards/rpi_pico/soc/rp2040.overlay` or
  `boards/rpi_pico/soc/rp2350.overlay`, `boards/rpi_pico/wifi-entropy.overlay` for Pico W, and, for storage,
  `boards/rpi_pico/storage/sdmmc.overlay` or `boards/rpi_pico/storage/sd_spi.overlay`. Add
  `boards/rpi_pico/ssh.overlay` when SSH is enabled on a W board.
- **STM32:** overlays `boards/blackpill_f411ce/board.overlay` or `boards/nucleo_h753zi/board.overlay`, followed
  by that board's `storage/sdmmc.overlay` or `storage/sd_spi.overlay` when storage is selected.

Apply the board overlay before the SoC and storage overlays. Omit a module with `-DCONFIG_ZF_<MODULE>=n` using
the [module table](firmware-build.md#optional-modules). Wi-Fi enables SSH by default; supply
`-DCONFIG_ZF_SSH_AUTHORIZED_KEY_FILE='"/absolute/path/to/authorized.pem"'` or disable SSH explicitly.

## ESP32-S3 family

The N16R8 target uses one PROCPU application and the Xtensa
toolchain; its `board.conf` selects the module's memory, heap and LED configuration. This example builds its native
SDMMC image:

```sh
west build -p always -b esp32s3_devkitc/esp32s3/procpu zephyrforge/firmware \
  -d zephyrforge/build/firmware -- \
  -DCONF_FILE="prj.conf;boards/esp32s3/board.conf" \
  -DCONFIG_ZF_SSH_SHELL=n \
  -DDTC_OVERLAY_FILE="boards/esp32s3/board.overlay;boards/esp32s3/storage/sdmmc.overlay"
```

## Raspberry Pi Pico family

| `--board` | Zephyr target | Radio |
| --- | --- | --- |
| `pico` | `rpi_pico/rp2040` | None |
| `pico_w` | `rpi_pico/rp2040/w` | Wi-Fi |
| `pico2` | `rpi_pico2/rp2350a/m33` | None |
| `pico2_w` | `rpi_pico2/rp2350a/m33/w` | Wi-Fi |

Pico builds use the Arm toolchain. Non-W builds do not fetch radio blobs. W builds enable Wi-Fi and fetch the
CYW43439 firmware and Murata-1YN CLM blob from the pinned Infineon HAL. Pico storage profiles use the project's
PIO SD host for native four-bit SDMMC or SPI0 for SD-over-SPI. The `none` profile omits SD drivers and device-tree
nodes. Pico W Wi-Fi uses Zephyr's non-cryptographic Xoshiro generator seeded by the experimental Pico entropy path,
including in builds without SSH. Secure-random APIs use PSA instead of Xoshiro.

Before a manual W-board build, fetch the pinned radio blobs:

```sh
west blobs fetch hal_infineon --allow-regex 'img/whd/resources/(firmware/COMPONENT_43439/43439A0\.bin|clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0\.clm_blob)$'
```

The W-board release configuration uses `WHD_COUNTRY_AUSTRALIA`. For a custom build, select the country that matches the
board's regulatory region. Create a Kconfig fragment with the selected value, for example:

```text
CONFIG_WHD_WIFI_COUNTRY="WHD_COUNTRY_UNITED_STATES"
```

For a manual W-board build, save the country fragment (here, `/absolute/path/to/pico-country.conf`) and use it as
an extra Kconfig fragment. This complete Pico W SDMMC example uses the country value shown above:

```sh
west build -p always -b rpi_pico/rp2040/w zephyrforge/firmware \
  -d zephyrforge/build/firmware-pico-w-country -- \
  -DEXTRA_CONF_FILE="/absolute/path/to/pico-country.conf" \
  -DCONFIG_ZF_SSH_SHELL=n \
  -DDTC_OVERLAY_FILE="boards/rpi_pico/board.overlay;boards/rpi_pico/soc/rp2040.overlay;boards/rpi_pico/storage/sdmmc.overlay;boards/rpi_pico/wifi-entropy.overlay"
```

For Pico 2 W, use target `rpi_pico2/rp2350a/m33/w`, replace the SoC overlay with
`boards/rpi_pico/soc/rp2350.overlay`, and omit `wifi-entropy.overlay`. The build wrapper does not accept country
customization. Use a wrapper-built
or available release image only where its Australia country setting is appropriate. Check
[distribution restrictions](../releases/README.md#component-distribution-decisions) before sharing binaries.
For a manual SPI build, replace the SDMMC storage overlay with
[`boards/rpi_pico/storage/sd_spi.overlay`](../../firmware/boards/rpi_pico/storage/sd_spi.overlay).

For the [experimental Pico W SSH image](../guides/diagnostic-shells.md#ssh) with a custom country, use the same
country fragment and an absolute path to the authorized PEM public key:

```sh
west build -p always -b rpi_pico/rp2040/w zephyrforge/firmware \
  -d zephyrforge/build/firmware-pico-w-experimental-ssh -- \
  -DEXTRA_CONF_FILE="/absolute/path/to/pico-country.conf" \
  -DDTC_OVERLAY_FILE="boards/rpi_pico/board.overlay;boards/rpi_pico/soc/rp2040.overlay;boards/rpi_pico/wifi-entropy.overlay;boards/rpi_pico/ssh.overlay" \
  -DCONFIG_MBEDTLS_PSA_P256M_DRIVER_ENABLED=n \
  -DCONFIG_ZF_SSH_AUTHORIZED_KEY_FILE='"/absolute/path/to/authorized.pem"'
```

## STM32 family

Both boards use the Arm toolchain and the manifest-pinned STM32 HAL without radio blobs. USB HID is enabled for
all storage profiles; Wi-Fi and BLE are unavailable. Native SD uses the STM32 memory-card disk driver, SPI uses
the generic SD stack, and neither is built into the `none` profile.

For example, from an initialized workspace:

```sh
west build -p always -b blackpill_f411ce/stm32f411xe zephyrforge/firmware \
  -d zephyrforge/build/firmware-blackpill_f411ce -- \
  -DCONF_FILE=prj.conf \
  -DDTC_OVERLAY_FILE="boards/blackpill_f411ce/board.overlay;boards/blackpill_f411ce/storage/sdmmc.overlay"
```

For NUCLEO use target `nucleo_h753zi/stm32h753xx` and its matching overlays. Both builds require the selected
devicetree code partition, reject MCUboot, and reserve the final 128 KiB flash sector for boot settings.
See [board facts](../hardware/README.md#stm32-targets) and [flashing](../guides/flashing.md#stm32-images).
