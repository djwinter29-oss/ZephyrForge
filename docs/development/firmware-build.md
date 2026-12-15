# Firmware builds

[Documentation](../README.md) / Development / Firmware builds

- [Build wrapper and output files](#build-with-the-wrapper)
- [Enable or disable optional modules](#optional-modules)
- [Build verification](#build-verification)
- [Customize a workspace](#custom-configuration-and-existing-workspaces)
- [Manual builds and Pico W country](manual-builds.md)
- [Release input checks and reproducibility](reproducible-builds.md)

For application changes and portable tests, see [firmware development](firmware.md).

## Build with the wrapper

Run the wrapper from the repository root. The first build needs network access and several GB of free space.
The wrapper prepares the Zephyr workspace and shared Python development environment, installs west and the manifest
dependencies, and applies the project's Zephyr patches. The environment also contains the editable Python host.
The `west.yml` manifest pins Zephyr 4.5.0 to immutable
commit `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` and imports its modules.
On Debian/Ubuntu-compatible Linux, the wrapper installs missing host packages through `apt-get`. On other
systems, install the prerequisites it reports with your package manager.

| Board and default storage | Command | Primary image |
| --- | --- | --- |
| ESP32-S3 N16R8, SDMMC | `bash tools/firmware/build.sh` | `build/firmware/zephyr/zephyr.bin` |
| Pico family, SDMMC | `bash tools/firmware/build.sh --board pico` | `build/firmware-pico/zephyr/zephyr.uf2` |
| Blackpill F411CE, SDMMC | `bash tools/firmware/build.sh --board blackpill_f411ce` | `build/firmware-blackpill_f411ce/zephyr/zephyr.bin` |
| NUCLEO-H753ZI, SDMMC | `bash tools/firmware/build.sh --board nucleo_h753zi` | `build/firmware-nucleo_h753zi/zephyr/zephyr.bin` |

For Pico W, Pico 2, or Pico 2 W, replace `pico` with `pico_w`, `pico2`, or `pico2_w` in the command
and output directory. For W boards, check the [Wi-Fi country setting](manual-builds.md#raspberry-pi-pico-family)
before use.

### Configuration and storage profiles

Pass `--storage` to select a profile and its board-specific overlay. For example, build an ESP32-S3 SPI image
with `bash tools/firmware/build.sh --storage sd-spi`.

| Profile | Boards | Output directory suffix |
| --- | --- | --- |
| `sdmmc` | ESP32-S3, Pico and STM32 families | No suffix |
| `sd-spi` | All supported boards | `-sd-spi` |
| `none` | All supported boards | `-no-storage` |

The build directory starts with `build/firmware`, followed by the Pico or STM32 board identifier for
those boards (none for ESP32-S3), then the profile suffix. The image filename is the same across profiles for each board.

Wrapper and manual builds include the storage benchmark whenever storage is built.
See the [SD reference](../reference/sd-storage.md) for storage behavior and the
[benchmark safety](../guides/sd-card.md#run-a-benchmark) before running it.

### Optional modules

Every module is a symbol in the `ZephyrForge modules` Kconfig menu. A module is on by default when the board's
devicetree describes its hardware, and it selects the Zephyr subsystems it needs. Pass `--without MODULE`
to omit a module or `--with MODULE` to explicitly enable one (both are repeatable). Each choice sets its
`CONFIG_ZF_*` symbol and gets a distinct build directory:

| Module/feature | Kconfig symbol | Default | Effect when omitted |
| --- | --- | --- | --- |
| `wifi` | `CONFIG_ZF_WIFI` | ESP32 and W boards | No Wi-Fi stack; `ssh-shell` cannot be enabled |
| `bluetooth` | `CONFIG_ZF_BLUETOOTH` | ESP32-S3 | No BLE peripheral |
| `ssh-shell` | `CONFIG_ZF_SSH_SHELL` | Off | No SSH diagnostic shell |
| UART shell | `CONFIG_ZF_UART_SHELL` | Off | No UART diagnostic shell |
| CPU load | `CONFIG_ZF_CPU_LOAD` | On | Runtime accounting is disabled and telemetry reports load unavailable |
| Die temperature | `CONFIG_ZF_TEMPERATURE` | Boards with a temperature sensor node | Sampling omitted; telemetry unavailable |
| `settings-save` | `CONFIG_ZF_SETTINGS_SAVE` | ESP32 boards; opt-in on boards with a `storage_partition` | Boot settings remain readable but cannot be changed persistently; save capability and writer are omitted |
| `usb-msc` | `CONFIG_ZF_USB_MSC` | Storage | Keeps storage but cannot export the card over USB; card-export commands report unsupported |
| `benchmark` | `CONFIG_ZF_STORAGE_BENCHMARK` | Storage | No storage benchmark |
| `led` | `CONFIG_ZF_LED` | ESP32-S3 board with LED node | No addressable LED control |

Use `--benchmark-chunk-size BYTES` to set the benchmark's aligned transfer buffer from 4 to 32 KiB
(default 4 KiB on Blackpill F411CE, 32 KiB elsewhere). Smaller values reduce static RAM use and increase the
number of filesystem operations.

For a lean image without changing the defaults, use `--without usb-msc --without benchmark`. Compare it with
the default for each target using fresh builds and their generated linker memory reports, configurations and
receipts; do not infer stack headroom from linked RAM. Measure stack and heap peaks under the intended workload
using the [resource qualification procedure](../validation/firmware-qualification.md#resource-and-responsiveness-budgets)
before reducing stack allocations.

Telemetry Report `3` remains available in every image because hosts use its uptime to track device freshness.
CPU-load and die-temperature fields independently report unavailable when their modules are omitted.

Diagnostic shells are disabled by default. `--with uart-shell` enables local diagnostics. `--with ssh-shell`
requires Wi-Fi, a dedicated SSH key partition and `--ssh-authorized-key PEM_FILE`; see
[SSH provisioning](../guides/console.md#ssh). A UART-shell build without SSH also includes the kernel shell;
its `kernel thread stacks` command reports each thread's unused stack.

USB HID management is always built and needs the board overlay's HID node; the build fails without it. SD storage
(`CONFIG_ZF_STORAGE`) follows the storage overlay selected by `--storage`. Storage never enables FAT formatting;
the build fails if a fragment enables it.

Omitted radios are never started, reported as enabled, or accepted by radio-switch commands; with both omitted,
the image does not advertise wireless support; USB HID management remains. Each explicit module choice appends
`-no-MODULE` or `-with-MODULE` to the build directory, so customized images never replace the default ones used by the flashing
and release wrappers. Suffixes are appended in the module table order.
The benchmark chunk-size choice adds `-benchmark-BYTES`.

Kconfig owns module dependencies and hardware availability. The wrapper configures first and stops before
compiling when the resolved configuration does not honor a `--with`, `--without` or chunk-size choice, for example
`--with wifi` on a board without a Wi-Fi radio or `--with ssh-shell` together with `--without wifi`.

Omitting a module at build time does not modify saved settings. To enable it again on a supported board, rebuild
with `--with MODULE` or omit the corresponding `--without` switch.
For example:

```sh
bash tools/firmware/build.sh --without wifi --without bluetooth
bash tools/firmware/build.sh --without usb-msc --without benchmark
bash tools/firmware/build.sh --without settings-save
bash tools/firmware/build.sh --with uart-shell --without cpu-load
bash tools/firmware/build.sh --benchmark-chunk-size 8192
```

An image without Wi-Fi still reports BLE state and saved/staged credentials when BLE is included.

After building, follow the [source upload steps](../guides/flashing.md#from-a-source-build).

## Build verification

For configuration changes, use a pristine build and inspect the generated `.config` and `zephyr.dts`.
No-storage builds must have `CONFIG_USBD_MSC_CLASS`, `CONFIG_DISK_ACCESS` and `CONFIG_FILE_SYSTEM` unset.
STM32 images must keep USB HID enabled and Wi-Fi/BLE disabled. Native STM32 storage selects `CONFIG_SDMMC_STM32`,
not `CONFIG_SDHC_STM32_SDIO`, which serves SDIO I/O cards rather than SD memory cards.
Storage-enabled builds must keep both `CONFIG_FS_FATFS_MOUNT_MKFS` and `CONFIG_FS_FATFS_MKFS` disabled.
A successful build checks software only, not physical wiring, card detection, mounting, or USB ownership.

CI builds the supported targets and representative feature-disabled variants. For release-input verification,
provenance limitations and cross-host comparisons, see [reproducible firmware builds](reproducible-builds.md).

### Cross-host image comparison

See [cross-host image comparison](reproducible-builds.md#cross-host-image-comparison).

## Firmware version

`ZEPHYRFORGE_VERSION=MAJOR.MINOR.PATCH` sets the firmware version; unset, builds use the development default.
Each component must be from 0 to 255 to fit the firmware identity report; invalid values fail configuration.
The wrapper records the version in the build identity. See [release automation](releases.md).

## Custom configuration and existing workspaces

The wrapper builds a standalone Zephyr application. It rejects `build.cmake-args` settings that override its
selected board, firmware profile, version, module switches, Zephyr base, SDK, or toolchain. Use a separate manual
west build when a configuration outside the wrapper options is required.

Firmware requires Python 3.12 or newer. `PYTHON` selects the interpreter used to create the project-root `.venv`
(for example `PYTHON=python3.12`). An existing venv must also use a compatible interpreter.
`VENV_DIR` selects another venv; relative paths are resolved from the current directory. The scripts do not
automatically select an unrelated active venv. To run manual west commands, activate the venv yourself.

When upgrading the pinned Zephyr baseline, preserve local dependency edits and use a separate workspace rather
than resetting a patched checkout. Use fresh build directories and the matching SDK.

For a moved checkout, the wrappers update `manifest.path` only if its old directory no longer exists and a local
firmware build cache identifies it as the previous application source. They do not redirect another manifest
checkout. A relocated build cache is cleaned only in the selected build directory, never at its old cached path.
West's automatic pristine handling covers a moved application source.

## Manual workspace setup

See [manual workspace setup](manual-builds.md#manual-workspace-setup).

### Manual builds

See [manual builds](manual-builds.md#manual-builds) for dependencies and board overlays.

## ESP32-S3 family

See the [ESP32-S3 manual build](manual-builds.md#manual-builds).

## Raspberry Pi Pico family

See [Pico manual builds](manual-builds.md#raspberry-pi-pico-family).

## STM32 family

See [STM32 manual builds](manual-builds.md#stm32-family).
