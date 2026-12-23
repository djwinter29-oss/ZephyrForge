# Firmware builds with the wrapper

[Documentation](../README.md) / Development / Firmware builds

- [Build wrapper and output files](#build-with-the-wrapper)
- [Enable or disable optional modules](#optional-modules)
- [Build verification](#build-verification)
- [Customize a workspace](#custom-configuration-and-existing-workspaces)
- [Manual builds and Pico W country](manual-firmware-builds.md)
- [Release input checks and reproducibility](../releases/reproducible-builds.md)

For application changes and portable tests, see [firmware development](firmware-development.md).

## Build with the wrapper

Run the wrapper from the repository root. The first build needs network access and several GB of free space.
The wrapper prepares the Zephyr workspace and shared Python development environment, installs west and the manifest
dependencies, and applies the project's Zephyr patches. The environment also contains the editable Python host.
The [west manifest](../../west.yml) pins the Zephyr commit and selects the imported modules.
On Debian/Ubuntu-compatible Linux, the wrapper installs missing host packages through `apt-get`. On other
systems, install the prerequisites it reports with your package manager.

| Board and default storage | Command | Primary image |
| --- | --- | --- |
| ESP32-S3 N16R8, SDMMC | `bash tools/firmware/build.sh --board esp32s3 --ssh-authorized-key /path/to/authorized.pem` | `build/firmware/zephyr/zephyr.bin` |
| Pico family, SDMMC | `bash tools/firmware/build.sh --board pico` | `build/firmware-pico/zephyr/zephyr.uf2` |
| Blackpill F411CE, SDMMC | `bash tools/firmware/build.sh --board blackpill_f411ce` | `build/firmware-blackpill_f411ce/zephyr/zephyr.bin` |
| NUCLEO-H753ZI, SDMMC | `bash tools/firmware/build.sh --board nucleo_h753zi` | `build/firmware-nucleo_h753zi/zephyr/zephyr.bin` |

The defaults are `--board esp32s3 --storage sdmmc`.
For Pico W, Pico 2, or Pico 2 W, replace `pico` with `pico_w`, `pico2`, or `pico2_w` in the command
and output directory. For W boards, check the [Wi-Fi country setting](manual-firmware-builds.md#raspberry-pi-pico-family)
before use. Wi-Fi builds enable SSH by default and require an authorized public key; use `--without ssh-shell` to
build without SSH. This applies to every storage profile on Pico W and Pico 2 W. For example:

```sh
bash tools/firmware/build.sh --board pico_w --storage sd-spi \
  --ssh-authorized-key /path/to/authorized.pem
```

### Configuration and storage profiles

Pass `--storage` to select a profile and its board-specific overlay. For example, build an ESP32-S3 SPI image
with `bash tools/firmware/build.sh --storage sd-spi --without ssh-shell`.

| Profile | Storage on all supported boards | Output directory suffix |
| --- | --- | --- |
| `sdmmc` | Native four-bit SD bus | No suffix |
| `sd-spi` | SD over SPI | `-sd-spi` |
| `none` | No SD drivers | `-no-storage` |

The build directory starts with `build/firmware`, followed by the Pico or STM32 board identifier for
those boards (none for ESP32-S3), then the profile suffix. The image filename is the same across profiles for each board.

### Optional modules

Use `--without MODULE` to omit a module or `--with MODULE` to enable it. Repeat for different modules.
The table lists wrapper names and corresponding `ZephyrForge modules` Kconfig symbols.

| Module/feature | Kconfig symbol | Default | Effect when omitted |
| --- | --- | --- | --- |
| `wifi` | `CONFIG_ZF_WIFI` | Boards with Wi-Fi | No Wi-Fi stack; `ssh-shell` cannot be enabled |
| `bluetooth` | `CONFIG_ZF_BLUETOOTH` | Boards with a supported BLE controller | No BLE peripheral |
| `ssh-shell` | `CONFIG_ZF_SSH_SHELL` | Wi-Fi builds | No SSH diagnostic shell |
| `uart-shell` | `CONFIG_ZF_UART_SHELL` | Off | No UART diagnostic shell |
| `cpu-load` | `CONFIG_ZF_CPU_LOAD` | On | Runtime accounting disabled; CPU load unavailable |
| `temperature` | `CONFIG_ZF_TEMPERATURE` | Boards with a temperature sensor node | Sampling disabled; temperature unavailable |
| `usb-msc` | `CONFIG_ZF_USB_MSC` | Storage | Keeps storage but cannot export the card over USB; card-export commands report unsupported |
| `benchmark` | `CONFIG_ZF_STORAGE_BENCHMARK` | Storage | No [storage benchmark](../guides/sd-card.md#run-a-benchmark) |
| `led` | `CONFIG_ZF_LED` | Board with a supported onboard LED | No onboard LED control |

Use `--benchmark-chunk-size BYTES` to set the benchmark's aligned transfer buffer from 4 to 32 KiB
(default 4 KiB on Blackpill F411CE and 32 KiB elsewhere). Smaller values reduce buffer memory use and increase
the number of filesystem operations. On RP2040 with SSH, the buffer uses shared system heap only during a benchmark;
on other configurations it reserves static RAM.

For a lean image without changing the defaults, use `--without usb-msc --without benchmark`. Compare it with
the default for each target using fresh builds and their generated linker memory reports, configurations and
receipts; do not infer stack headroom from linked RAM. Measure stack and heap peaks under the intended workload
before reducing stack allocations.

Telemetry Report `3` remains available in every image because hosts use its uptime to track device freshness.
CPU-load and die-temperature fields independently report unavailable when their modules are omitted.

SSH requires Wi-Fi, a dedicated SSH key partition and `--ssh-authorized-key PEM_FILE`; see
[SSH provisioning](../guides/diagnostic-shells.md#ssh). A UART-shell build without SSH also includes the kernel shell; its
`kernel thread stacks` command reports each thread's unused stack. Published images explicitly disable SSH because
they cannot contain a user's authorized public key.

USB HID management is always built and needs the board overlay's HID node; the build fails without it. SD storage
(`CONFIG_ZF_STORAGE`) follows the storage overlay selected by `--storage`. Storage never enables FAT formatting;
the build fails if a fragment enables it. Boot settings saving is always built and requires a `storage_partition`.

Omitted radios cannot be enabled at runtime. Removing a module does not erase saved settings. With both radios
omitted the image advertises no wireless support; with Bluetooth alone it still reports BLE and credential status.

Each explicit choice appends `-no-MODULE` or `-with-MODULE` to the build directory in table order, followed by
`-benchmark-BYTES` if specified. These builds are separate from the defaults.

Kconfig owns module dependencies and hardware availability. The wrapper configures first and stops before
compiling when SSH cannot be enabled by default or the resolved configuration does not honor a `--with`,
`--without` or chunk-size choice, for example
`--with wifi` on a board without a Wi-Fi radio or `--with ssh-shell` together with `--without wifi`.

Examples:

```sh
bash tools/firmware/build.sh --without wifi --without bluetooth
bash tools/firmware/build.sh --without ssh-shell --without usb-msc --without benchmark
bash tools/firmware/build.sh --without ssh-shell --with uart-shell --without cpu-load
bash tools/firmware/build.sh --without ssh-shell --benchmark-chunk-size 8192
```

After building, follow the [source upload steps](../guides/flashing.md#from-a-source-build).

## Build verification

For configuration changes, use a pristine build and inspect the generated `.config` and `zephyr.dts`.
No-storage builds must have `CONFIG_USBD_MSC_CLASS`, `CONFIG_DISK_ACCESS` and `CONFIG_FILE_SYSTEM` unset.
STM32 images must keep USB HID enabled and Wi-Fi/BLE disabled. Native STM32 storage selects `CONFIG_SDMMC_STM32`,
not `CONFIG_SDHC_STM32_SDIO`, which serves SDIO I/O cards rather than SD memory cards.
Storage-enabled builds must keep both `CONFIG_FS_FATFS_MOUNT_MKFS` and `CONFIG_FS_FATFS_MKFS` disabled.
A successful build checks software only, not physical wiring, card detection, mounting, or USB ownership.

CI builds the supported targets and representative feature-disabled variants.

### [Cross-host image comparison](../releases/reproducible-builds.md#cross-host-image-comparison)

## Firmware version

`ZEPHYRFORGE_VERSION=MAJOR.MINOR.PATCH` sets the firmware version; unset, builds use the development default.
Each component must be from 0 to 255 to fit the firmware identity report; invalid values fail configuration.
The wrapper records the version in the build identity. See [release automation](../releases/README.md).

## Custom configuration and existing workspaces

The wrapper builds a standalone Zephyr application. It rejects `build.cmake-args` settings that override its
selected board, firmware profile, version, module switches, Zephyr base, SDK, or toolchain. Use a separate
[manual build](manual-firmware-builds.md) for other configurations.

Firmware requires Python 3.12 or newer. `PYTHON` selects the interpreter used to create the project-root `.venv`
(for example `PYTHON=python3.12`). An existing venv must also use a compatible interpreter.
`VENV_DIR` selects another venv; relative paths are resolved from the current directory. The scripts do not
automatically select an unrelated active venv. To run manual west commands, activate the venv yourself.

For a moved checkout, the wrappers update `manifest.path` only if its old directory no longer exists and a local
firmware build cache identifies it as the previous application source. They do not redirect another manifest
checkout. A relocated build cache is cleaned only in the selected build directory, never at its old cached path.
West's automatic pristine handling covers a moved application source.

## Related manual builds

These entries preserve established build-guide links while keeping the procedures in their authoritative guide.

### [Manual workspace setup](manual-firmware-builds.md#manual-workspace-setup)

### [Manual builds](manual-firmware-builds.md#manual-builds)

#### [ESP32-S3 family](manual-firmware-builds.md#esp32-s3-family)

#### [Raspberry Pi Pico family](manual-firmware-builds.md#raspberry-pi-pico-family)

#### [STM32 family](manual-firmware-builds.md#stm32-family)
