# Firmware builds

[Documentation](../README.md) / Development / Firmware builds

- [Build wrapper and output files](#build-with-the-wrapper)
- [Enable or disable optional modules](#optional-modules)
- [Build verification](#build-verification)
- [Customize an existing workspace](#custom-configuration-and-existing-workspaces)
- [Set up a manual workspace](#manual-workspace-setup)
- [Configure Pico W's Wi-Fi country](#raspberry-pi-pico-family)

For application changes and portable tests, see [firmware development](firmware.md).

## Build with the wrapper

Run the wrapper from the repository root. The first build needs network access and several GB of free space.
The wrapper prepares the Zephyr workspace and Python virtual environment, installs west 1.5.0 and the manifest
dependencies, and applies the project's Zephyr patches. The `west.yml` manifest pins Zephyr 4.3.2 to immutable
commit `28af05ca658cbacf745fd5b099566311c58ccb1d` and imports its modules.
On Debian/Ubuntu-compatible Linux, the wrapper installs missing host packages through `apt-get`. On other
systems, install the prerequisites it reports with your package manager.

| Board and default storage | Command | Primary image |
| --- | --- | --- |
| ESP32-S3 N16R8, SDMMC | `bash tools/firmware/build.sh` | `build/firmware/zephyr/zephyr.bin` |
| ESP32-C6 N8, no storage | `bash tools/firmware/build.sh --board esp32c6` | `build/firmware-esp32c6-no-storage/zephyr/zephyr.bin` |
| Pico family, SDMMC | `bash tools/firmware/build.sh --board pico` | `build/firmware-pico/zephyr/zephyr.uf2` |
| Blackpill F411CE, SDMMC | `bash tools/firmware/build.sh --board blackpill_f411ce` | `build/firmware-blackpill_f411ce/zephyr/zephyr.bin` |
| NUCLEO-H753ZI, SDMMC | `bash tools/firmware/build.sh --board nucleo_h753zi` | `build/firmware-nucleo_h753zi/zephyr/zephyr.bin` |

For Pico W, Pico 2, or Pico 2 W, replace `pico` with `pico_w`, `pico2`, or `pico2_w` in the command
and output directory. For W boards, check the [Wi-Fi country setting](#raspberry-pi-pico-family) before use.

### Configuration and storage profiles

Pass `--storage` to select a profile and its board-specific overlay. For example, build an ESP32-S3 SPI image
with `bash tools/firmware/build.sh --storage sd-spi`.

| Profile | Boards | Output directory suffix |
| --- | --- | --- |
| `sdmmc` | ESP32-S3, Pico and STM32 families | No suffix |
| `sd-spi` | All supported boards | `-sd-spi` |
| `none` | All supported boards | `-no-storage` |

The build directory starts with `build/firmware`, followed by `-esp32c6`, the Pico or STM32 board identifier for
those boards, then the profile suffix. The image filename is the same across profiles for each board.

Wrapper and manual builds include the storage benchmark whenever storage and USB HID control are both built, so
ESP32-C6 storage builds omit it. Kconfig enforces that dependency.
See the [SD reference](../reference/sd-storage.md) for storage behavior and the
[benchmark safety](../guides/sd-card.md#run-a-benchmark) before running it.

### Optional modules

Every module is a symbol in the `ZephyrForge modules` Kconfig menu. A module is on by default when the board's
devicetree describes its hardware, and it selects the Zephyr subsystems it needs. Pass `--without MODULE`
to omit a module or `--with MODULE` to explicitly enable one (both are repeatable). Each choice sets its
`CONFIG_ZF_*` symbol and gets a distinct build directory:

| Module/feature | Kconfig symbol | Default | Effect when omitted |
| --- | --- | --- | --- |
| `wifi` | `CONFIG_ZF_WIFI` | ESP32 and W boards | No Wi-Fi stack; `tcp-shell` cannot be enabled |
| `bluetooth` | `CONFIG_ZF_BLUETOOTH` | ESP32 boards | No BLE peripheral or Control-key authentication; rejected on ESP32-C6, whose only management link is BLE |
| `tcp-shell` | `CONFIG_ZF_TCP_SHELL` | Off | No unauthenticated plaintext TCP diagnostic shell |
| UART shell | `CONFIG_ZF_UART_SHELL` | Off | No UART diagnostic shell |
| CPU load | `CONFIG_ZF_CPU_LOAD` | On | Runtime accounting is disabled and telemetry reports load unavailable |
| Die temperature | `CONFIG_ZF_TEMPERATURE` | Boards with a temperature sensor node | Sampling omitted; telemetry unavailable |
| `settings-save` | `CONFIG_ZF_SETTINGS_SAVE` | ESP32 boards; opt-in on boards with a `storage_partition` | Boot settings remain readable but cannot be changed persistently; save capability and writer are omitted |
| `usb-hid` | `CONFIG_ZF_USB_HID` | Boards with a HID node | No native USB HID management; Bluetooth must remain enabled |
| `usb-msc` | `CONFIG_ZF_USB_MSC` | Storage with USB HID | Keeps storage but cannot export the card over USB; card-export commands report unsupported |
| `benchmark` | `CONFIG_ZF_STORAGE_BENCHMARK` | Storage with USB HID | No storage benchmark |
| `led` | `CONFIG_ZF_LED` | ESP32-S3 board with LED node | No addressable LED control |

Use `--benchmark-chunk-size BYTES` to set the benchmark's aligned transfer buffer from 4 to 32 KiB
(default 4 KiB on Blackpill F411CE, 32 KiB elsewhere). Smaller values reduce static RAM use and increase the
number of filesystem operations.

Telemetry Report `3` remains available in every image because hosts use its uptime to track device freshness.
CPU-load and die-temperature fields independently report unavailable when their modules are omitted.

Diagnostic shells are disabled by default. `--with uart-shell` and `--with tcp-shell` enable them; the TCP shell
requires Wi-Fi and is unauthenticated plaintext for trusted networks only. A UART-shell build without the TCP shell
also includes the kernel shell; its `kernel thread stacks` command reports each thread's unused stack.

USB HID management (`CONFIG_ZF_USB_HID`) follows the board overlay's HID node, and SD storage
(`CONFIG_ZF_STORAGE`) follows the storage overlay selected by `--storage`. Storage never enables FAT formatting;
the build fails if a fragment enables it, or if neither USB HID nor Bluetooth management remains.

Omitted radios are never started, reported as enabled, or accepted by radio-switch commands; with both omitted,
the image does not advertise wireless management. Each explicit module choice appends `-no-MODULE` or
`-with-MODULE` to the build directory, so customized images never replace the default ones used by the flashing
and release wrappers. Suffixes are appended in the module table order.
The benchmark chunk-size choice adds `-benchmark-BYTES`.

Kconfig owns module dependencies and hardware availability. The wrapper configures first and stops before
compiling when the resolved configuration does not honor a `--with`, `--without` or chunk-size choice, for example
`--with wifi` on a board without a Wi-Fi radio or `--with tcp-shell` together with `--without wifi`.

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

After building, follow the [source upload steps](../guides/flashing.md#from-a-source-build). On a fresh ESP32-C6,
retain the build directory for [first-key commissioning](../guides/esp32c6-commissioning.md).

## Build verification

For configuration changes, use a pristine build and inspect the generated `.config` and `zephyr.dts`.
No-storage builds must have `CONFIG_USBD_MSC_CLASS`, `CONFIG_DISK_ACCESS` and `CONFIG_FILE_SYSTEM` unset.
STM32 images must keep USB HID enabled and Wi-Fi/BLE disabled. Native STM32 storage selects `CONFIG_SDMMC_STM32`,
not `CONFIG_SDHC_STM32_SDIO`, which serves SDIO I/O cards rather than SD memory cards.
Storage-enabled builds must keep both `CONFIG_FS_FATFS_MOUNT_MKFS` and `CONFIG_FS_FATFS_MKFS` disabled.
A successful build checks software only, not physical wiring, card detection, mounting, or USB ownership.

CI builds the supported targets, builds representative Wi-Fi, Bluetooth, MSC and settings-save-disabled variants,
and packages default images with build identity and available dependency license notices. The build receipt records
the resolved west manifest, generated `.config` and `zephyr.dts` digests, Python package/version inventory, actual
compiler and build-tool versions, and the Zephyr patch-set digest. Firmware packages retain the frozen manifest,
configuration, device tree, Python inventory and machine-readable receipt alongside the image; see the
[release package contents](releases.md#release-assets) and the linked flashing guides.
Release and preflight builds reject a dirty or mismatched source checkout, dependency edits beyond approved patches,
undeclared source inputs, blob checksum mismatches, and tooling outside the enforced hash lock.
Installed tooling files are checked against their distribution RECORD hashes; source/version matching alone is not
accepted when recorded files have changed. Dependency/SDK receipts are compared before and after compilation.
Local builds preserve developer edits and report deviations without resetting dependency worktrees.
Receipts include a dependency-content inventory and the requirements lock. Release SDK validation compares installed
distribution files and the selected compiler tree against repository-pinned official archive checksums. Relocated
host-tool content is hashed separately; this is not a claim that every generated byte is archive-identical.

The bootstrap installs hash-locked build wheels before installing source-only dependencies without build isolation,
so their build dependencies cannot be resolved independently. The supported release environment is Linux with Python
3.12; the same lock is also checked locally on Linux/Python 3.13. Use a dedicated `VENV_DIR` rather than sharing a
development environment containing unrelated packages. Set `ZEPHYRFORGE_RELEASE_BUILD=1` to apply release input checks
locally. These checks do not authorize flashing or publication.

After an explicit dependency upgrade, initialize the pinned workspace and regenerate both locks with pip-tools 7.7.0:

```sh
pip-compile --generate-hashes --allow-unsafe --no-header --no-annotate --no-emit-index-url --no-emit-trusted-host --output-file tools/firmware/bootstrap.lock tools/firmware/bootstrap.in
pip-compile --generate-hashes --allow-unsafe --no-header --no-annotate --no-emit-index-url --no-emit-trusted-host --output-file tools/firmware/requirements.lock tools/firmware/requirements.in
```

Validate installation in two fresh environments, using fresh build directories and the same source, configuration,
firmware version and `SOURCE_DATE_EPOCH`. Incremental caches can retain old compile-time strings after the epoch changes.
Compare image hashes and retain host architecture, distribution and tool versions with the results. Two environments
on one host establish only local reproducibility; compare selected targets on another clean supported host before
claiming cross-host reproducibility. The input checks do not hash-lock the host OS and its build tools.
Receipts may differ in environment paths and inventories; do not infer bit-identical firmware from normalized archive
timestamps. SDK checksum changes must be reviewed against the official distribution, not accepted from a local cache.

### Cross-host image comparison

Use two fresh, clean checkouts of the same authorized candidate commit in separately initialized supported Linux
workspaces. No build directory may come from an earlier candidate. The release-input gate intentionally refuses an
uncommitted worktree; obtain integration authorization rather than bypassing it.

From each checkout, select the same firmware version (the following uses `0.1.0` as an example) and run:

```sh
export ZEPHYRFORGE_VERSION=0.1.0
export SOURCE_DATE_EPOCH="$(git show -s --format=%ct HEAD)"
export VENV_DIR="$PWD/build/repro-venv"
export ZEPHYRFORGE_RELEASE_BUILD=1
bash tools/firmware/build.sh --board esp32s3 --storage sdmmc
bash tools/firmware/build.sh --board esp32c6 --storage none
sha256sum build/firmware/zephyr/zephyr.bin build/firmware-esp32c6-no-storage/zephyr/zephyr.bin
```

Retain both hosts' image hashes, receipts, dependency inputs, frozen manifests, generated configuration/DTS and
host/tool identities. Compare each target independently. If hashes differ, preserve both outputs and compare
source/version/epoch, configuration, resolved dependencies, SDK/compiler identity and host tools before concluding
that the firmware is reproducible. Do not normalize a differing image or replace an existing release asset.
Equal images establish only the tested target/configuration/host combinations, not every supported target or OS.

## Firmware version

`ZEPHYRFORGE_VERSION=MAJOR.MINOR.PATCH` sets the release firmware version; unset, builds use the development default
in `firmware/CMakeLists.txt`. Each component must be from 0 to 255 to fit the firmware identity report, and invalid
values fail configuration. CMake generates `app/version.h` in the build directory from `src/app/version.h.in`, with the
version string and its numeric components. The wrapper always passes the version, empty for the default, so reusing a
build directory with a different version regenerates the header, and it records the generated version in the build
identity. See [release automation](releases.md).

## Custom configuration and existing workspaces

The wrapper builds a standalone Zephyr application. It rejects `build.cmake-args` settings that override its
selected board, firmware profile, version, module switches, Zephyr base, SDK, or toolchain. Use a separate manual
west build when a configuration outside the wrapper options is required.

`PYTHON` selects the interpreter used to create the workspace venv (for example `PYTHON=python3.12`).
`VENV_DIR` selects another venv; relative paths are resolved from the current directory. The scripts do not
automatically select an unrelated active venv. To run manual west commands, activate the workspace venv yourself.

For a moved checkout, the wrappers update `manifest.path` only if its old directory no longer exists and a local
firmware build cache identifies it as the previous application source. They do not redirect another manifest
checkout. A relocated build cache is cleaned only in the selected build directory, never at its old cached path.
West's automatic pristine handling covers a moved application source.

Use the [manual workspace setup](#manual-workspace-setup) to manage dependencies yourself. Then select
[ESP32-S3](#esp32-s3-family), [ESP32-C6](#esp32-c6-family), [Pico](#raspberry-pi-pico-family), or
[STM32](#stm32-family).

## Manual workspace setup

Use this instead of automatic setup when you need to manage dependencies yourself. The Linux example uses
Python 3.12, Zephyr 4.3.2, and Zephyr SDK 0.17.4. Install Zephyr's
[host prerequisites](https://docs.zephyrproject.org/4.3.0/develop/getting_started/index.html), including CMake,
Ninja, the device-tree compiler, compiler utilities, and Python venv support.

Run manual `west` commands from the workspace root with the application checkout named `zephyrforge`.

From outside this repository:

```sh
mkdir zephyrforge-workspace
cd zephyrforge-workspace
git clone https://github.com/djwinter29-oss/ZephyrForge zephyrforge
python3.12 -m venv .venv
. .venv/bin/activate
python -m pip install west==1.5.0
west init -l zephyrforge
west update --narrow -o=--depth=1
python -m pip install -r zephyr/scripts/requirements-base.txt
```

For ESP32-S3, install the Espressif requirements, radio blobs, and Xtensa toolchain:

```sh
python -m pip install -r modules/hal/espressif/zephyr/requirements.txt
west blobs fetch hal_espressif
west sdk install --version 0.17.4 --toolchains xtensa-espressif_esp32s3_zephyr-elf
```

ESP32-C6 uses the same Espressif requirements and blobs, but the `riscv64-zephyr-elf` SDK toolchain.
Pico boards use `arm-zephyr-eabi` and do not need Espressif requirements or blobs; W boards need the
[Infineon blobs](#raspberry-pi-pico-family). Radio blobs have their own licenses.
If SDK discovery fails, set `ZEPHYR_SDK_INSTALL_DIR` to the installed SDK directory.

Apply the project's patches before a manual target build:

```sh
bash zephyrforge/tools/firmware/apply-zephyr-patches.sh "$(west list zephyr -f '{abspath}')"
```

For an existing checkout, put it at `zephyrforge-workspace/zephyrforge` or use a Linux symlink, then run
`west init -l zephyrforge` in the new workspace. Do not nest a second workspace inside an existing one.
The manifest pins Zephyr and imports only the required modules; do not substitute an unrelated Zephyr checkout.

### Manual builds

The wrapper is the supported path for standard images. A custom `west build` needs `firmware/prj.conf`, the board
configuration, and the hardware overlays; Kconfig then enables the modules that hardware supports. Paths in
`CONF_FILE` and `DTC_OVERLAY_FILE` are relative to `firmware/`:

- **ESP32-S3:** add `boards/esp32s3/board.conf`; overlays `boards/esp32s3/board.overlay` and, for storage,
  `boards/esp32s3/storage/sdmmc.overlay` or `boards/esp32s3/storage/sd_spi.overlay`.
- **ESP32-C6:** overlays `boards/esp32c6/board.overlay` and, for storage, `boards/esp32c6/storage/sd_spi.overlay`.
- **Pico family:** overlays `boards/rpi_pico/board.overlay`, the matching `boards/rpi_pico/soc/rp2040.overlay` or
  `boards/rpi_pico/soc/rp2350.overlay`, and, for storage, `boards/rpi_pico/storage/sdmmc.overlay` or
  `boards/rpi_pico/storage/sd_spi.overlay`.
- **STM32:** overlays `boards/blackpill_f411ce/board.overlay` or `boards/nucleo_h753zi/board.overlay`, followed
  by that board's `storage/sdmmc.overlay` or `storage/sd_spi.overlay` when storage is selected.

Apply the board overlay before the SoC and storage overlays. Omit a module with `-DCONFIG_ZF_<MODULE>=n` from the
table above. The example builds the standard ESP32-S3 native SDMMC image from an initialized workspace:

```sh
west build -p always -b esp32s3_devkitc/esp32s3/procpu zephyrforge/firmware \
  -d zephyrforge/build/firmware -- \
  -DCONF_FILE="prj.conf;boards/esp32s3/board.conf" \
  -DDTC_OVERLAY_FILE="boards/esp32s3/board.overlay;boards/esp32s3/storage/sdmmc.overlay"
```

## ESP32-S3 family

The N16R8 target uses one PROCPU application and the Xtensa toolchain. The `board.conf` selects the module's memory,
heap, and LED configuration.

## ESP32-C6 family

The N8 target uses the high-performance core and RISC-V toolchain. Its only storage option is SPI2; see the
[SD-card wiring guide](../hardware/sd-card-wiring.md). For dashboard availability and first use, see
[Getting Started](../getting-started.md).

## Raspberry Pi Pico family

The wrapper supports the following Zephyr targets:

| `--board` | Zephyr target | Radio |
| --- | --- | --- |
| `pico` | `rpi_pico/rp2040` | None |
| `pico_w` | `rpi_pico/rp2040/w` | Wi-Fi |
| `pico2` | `rpi_pico2/rp2350a/m33` | None |
| `pico2_w` | `rpi_pico2/rp2350a/m33/w` | Wi-Fi |

Pico builds use the Arm toolchain. Non-W builds do not fetch radio blobs. W builds enable Wi-Fi and fetch the
CYW43439 firmware and Murata-1YN CLM blob from the pinned Infineon HAL. Pico storage profiles use the project's
PIO SD host for native four-bit SDMMC or SPI0 for SD-over-SPI. The `none` profile omits SD drivers and device-tree
nodes.

Before a manual W-board build, fetch the pinned radio blobs:

```sh
west blobs fetch hal_infineon --allow-regex 'img/whd/resources/(firmware/COMPONENT_43439/43439A0\.bin|clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0\.clm_blob)$'
```

The W-board release images use `WHD_COUNTRY_AUSTRALIA`. For a custom build, select the country that matches the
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
  -DDTC_OVERLAY_FILE="boards/rpi_pico/board.overlay;boards/rpi_pico/soc/rp2040.overlay;boards/rpi_pico/storage/sdmmc.overlay"
```

For Pico 2 W, use target `rpi_pico2/rp2350a/m33/w` and replace the SoC overlay with
`boards/rpi_pico/soc/rp2350.overlay`. The build wrapper does not accept country customization. Use a release or
wrapper-built image only where its Australia country setting is appropriate. For a manual SPI build, select
`sd_spi.overlay` instead of `storage/sdmmc.overlay`. Standard target and storage combinations are simpler to build
with the wrapper.

## STM32 family

Use `--board blackpill_f411ce` or `--board nucleo_h753zi`, with `--storage sdmmc`, `sd-spi`, or `none`.
Both use the Arm toolchain and the manifest-pinned STM32 HAL without radio blobs. USB HID is enabled in all
three profiles; Wi-Fi and BLE are unavailable. Native SD uses the STM32 memory-card disk driver, SPI uses the
existing generic SD stack, and neither is built into `none`.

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
