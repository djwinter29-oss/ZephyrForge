# Firmware development

[Documentation](../README.md) / Development / Firmware

For workspace setup, board selection, and image outputs, use [firmware builds](firmware-build.md).
This guide covers application changes and the checks to run before submitting them.

- [Place a change](#where-to-put-a-change)
- [Run portable unit tests](#host-native-unit-tests) and [feature-gate checks](#storage-feature-gates)
- [Run Zephyr native tests](#zephyr-native-wi-fi-tests)
- [Check builds and tooling](#build-and-tooling-checks)
- [Board-specific ESP32-S3 LED integration](#esp32-s3-rgb-led-integration)

## Where to put a change

Keep portable policy separate from Zephyr drivers and callbacks. Product-specific work belongs in its own service,
not in the management loop or under the application lock. Read the
[architecture](architecture.md) before changing startup, concurrency, or resource ownership.

Group code by the service that owns it, not by the transport that uses it. Keep board wiring in hardware
configuration, and portable policy independent of USB framing and Zephyr drivers.

| Directory under `firmware/` | Responsibility |
| --- | --- |
| `Kconfig`, `boards/` | Module selection, pin assignments and hardware overlays |
| `src/app/`, `src/platform/` | Lifecycle, board integration and SoC/board facts |
| `src/platform/board/` | Shared board API plus build-selected board pin implementations |
| `src/platform/soc/` | Shared SoC API plus build-selected family identity, memory and clock implementations |
| `src/led/` | LED feature service and build-selected RGB/GPIO backends |
| `src/settings/` | Shared boot-settings cache, record persistence and recovery |
| `src/management/`, `src/protocol/` | Control and wire encoding |
| `src/shell/` | Authenticated SSH shell backend and future shell transports |
| `src/usb/` | Native USB device, HID and mass-storage integration |
| `src/wifi/`, `src/bluetooth/`, `src/storage/`, `src/benchmark/` | Feature services and their adapters |
| `src/drivers/` | Zephyr API implementations, grouped by hardware family when target-specific |
| `src/crypto/` | Portable cryptographic primitives |
| `tests/ztest/` | Portable, feature-gate and Zephyr `native_sim` suites |
| `tests/hardware/` | Target-side hardware tests with no Python, .NET, dashboard or host-codec dependency |

Firmware LED source checks live at the repository-level `tests/firmware/`. The repository-level `tests/hardware/`
runner is host-driven USB qualification, not firmware HIL coverage, and depends on the Python host package.

Mirror the production `src/` path in the [portable test tree](../../firmware/tests/ztest/portable/README.md).
Mock narrow service interfaces rather than recreating Zephyr internals with fake headers. Changes to reports or
commands also need matching host and specification updates.
Disabled-service stubs belong in their service header unless the service is always compiled; in that case, keep
the disabled implementations in the service source and leave declarations in the header.
Select each module through its `CONFIG_ZF_*` symbol; see [optional modules](firmware-build.md#optional-modules).
The RP2040 Pico W fallback random source is suitable for noncryptographic network identifiers only; authentication
challenges must use a cryptographically secure source. Pico 2 W uses Zephyr's RP2350 entropy driver instead.

## Host-native unit tests

Use a dedicated Python environment for native tests, separate from the release build environment. CI uses Python 3.12
on Linux. From the repository root, set up the [development environment](host-tools.md) with the initialized
workspace path (here the parent directory), then activate it:

```sh
python3 tools/devenv/setup.py --workspace ..
. .venv/bin/activate
export ZEPHYR_BASE="$(west list zephyr -f '{abspath}')"
```

In an initialized Zephyr workspace with the host toolchain, run:

```sh
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/portable \
  -p native_sim/native/64 --inline-logs -O build/twister-portable
```

They use ztest and, where needed, Zephyr's FFF. The default run includes all portable cases and separately
exercises the benchmark cases with alternative alignment and transfer sizes.

The suites cover control admission and results, report layouts, storage ownership, benchmark cancellation,
credential staging, settings records, board facts, Wi-Fi policy, and SDIO encoding. They compile
production portable modules as C11 with warnings treated as errors. Flash and media operations use test doubles;
the tests do not mount, format, or write a real card.
Portable suites using fake flash disable the simulator, so they do not create a flash backing file.

### Storage feature gates

The control and report-composition suites cover SPI, no storage, and storage without USB mass storage.
Run all their configurations with:

```sh
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/portable/management/control \
  -T firmware/tests/ztest/portable/management/report_builder -p native_sim/native/64
```

The no-MSC configuration retains storage while checking that card-export commands are unsupported.
The portable disabled-Wi-Fi suite also checks BLE and credential-staging reports without a network driver.

### Benchmark transfer boundaries

Check SPI alignment and non-divisor, non-power-of-two buffer lengths as well as the default suite:

```sh
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/portable -p native_sim/native/64 -s zephyrforge.portable.benchmark_spi
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/portable -p native_sim/native/64 -s zephyrforge.portable.benchmark_12000
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/portable -p native_sim/native/64 -s zephyrforge.portable.benchmark_32764
```

These checks enforce exact byte counts and phase timing through final close/sync, including cancellation and failures.

## Zephyr native runtime, transport and filesystem tests

In an initialized workspace, apply the maintained Zephyr patches before testing the production SD stack:

```sh
bash tools/firmware/internal/apply-zephyr-patches.sh "$ZEPHYR_BASE"
west build -b native_sim/native/64 firmware/tests/ztest/native/runtime -d build/native-runtime -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-runtime/zephyr/zephyr.exe --flash_in_ram
west build -b native_sim/native/64 firmware/tests/ztest/native/usb-publication -d build/native-usb-publication -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-usb-publication/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/ble-gatt -d build/native-ble-gatt -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-ble-gatt/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/filesystem-benchmark -d build/native-filesystem-benchmark -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-filesystem-benchmark/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/usb-msc -d build/native-usb-msc -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-usb-msc/zephyr/zephyr.exe
```

The runtime suite exercises current CPU-clock reporting when the clock driver is unavailable, real application
synchronization, asynchronous settings with simulated flash, storage ownership with controlled media,
recursive-lock timing, and the production SD stack's no-write-replay policy.
Keep `--flash_in_ram` when running flash-backed native tests directly; otherwise Zephyr creates `flash.bin` in
the current directory.
USB tests exercise publication, descriptors, Feature callbacks and delayed completion with controlled stack boundaries.
BLE tests exercise public services, advertising and connection handling; they require no radio adapter.
The filesystem suite runs the actual benchmark engine and FatFs adapter on a RAM disk, including short I/O and cleanup
failures. Only its simulated disk is formatted during setup. MSC tests exercise actual disk callbacks, ownership and
deferred detach/reattach failures. These suites do not establish physical flash durability, SD electrical behavior,
RF performance or USB host compatibility.

Run both USB publication configurations, including the no-storage image, with:

```sh
ZEPHYR_TOOLCHAIN_VARIANT=host python "$ZEPHYR_BASE/scripts/twister" \
  -T firmware/tests/ztest/native/usb-publication -p native_sim/native/64
```

STM32 boundary tests compile the production board/clock/flash hooks and the patched native disk driver:

```sh
west build -b native_sim/native/64 firmware/tests/ztest/native/platform/stm32 -d build/native-stm32-board-spi -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-stm32-board-spi/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/platform/stm32 -d build/native-stm32-board-sdmmc -- -DZEPHYR_TOOLCHAIN_VARIANT=host -DZF_TEST_NATIVE_SD=ON "-DDTC_OVERLAY_FILE=app.overlay;native.overlay"
build/native-stm32-board-sdmmc/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/stm32-disk -d build/native-stm32-disk -- -DZEPHYR_TOOLCHAIN_VARIANT=host
build/native-stm32-disk/zephyr/zephyr.exe
```

These check full-UID fingerprints, GPIO port/signal order, fixed-clock admission, factory flash readings,
CID validity/order, bounded waits and no write replay with narrow HAL doubles. They do not test STM32 electrical
behavior or physical interrupt timing.

## Zephyr native Wi-Fi tests

These suites use the real application and Zephyr scheduling with a dummy interface and controlled driver responses.
The driver adapter selects a registered Zephyr Wi-Fi network manager when present and otherwise uses the vendor
offload operation table. Scan results still use the selected operation's typed callback, avoiding the network-event
queue while remaining compatible with a future manager backend.
The current pinned CYW43439 WIFI5 HAL lacks the association interface required by Zephyr's WPA supplicant manager;
the build rejects that unsupported combination. ESP32 station-only mode currently falls back to its vendor operation
table. Enabling a real manager backend remains a target-specific configuration change, not an application API change.
From the repository root in an initialized workspace with the native toolchain available:

```sh
west build -b native_sim/native/64 firmware/tests/ztest/native/wifi -d build/native-wifi
build/native-wifi/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/wifi-esp32 -d build/native-wifi-esp32
build/native-wifi-esp32/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/wifi-esp32 -d build/native-wifi-driver-esp32 -- -DZF_TEST_WIFI_DRIVER=ON
build/native-wifi-driver-esp32/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/wifi-esp32 -d build/native-wifi-driver-airoc -- -DZF_TEST_WIFI_DRIVER=ON -DZF_TEST_WIFI_AIROC=ON
build/native-wifi-driver-airoc/zephyr/zephyr.exe
west build -b native_sim/native/64 firmware/tests/ztest/native/wifi-recovery -d build/native-wifi-recovery
build/native-wifi-recovery/zephyr/zephyr.exe
```

- The AIROC-style worker suite checks blocking request isolation, DHCP-bound completion, candidate replacement,
  delayed interface loss from a previous connection, queued versus dispatched scan timeouts, scan completion
  during link-event bursts, and wakeup-driven dispatch after a request becomes idle.
- The ESP32-style suite checks disconnected, inactive and disabled interface observations, retained-address and
  query-failure guards, scan progress during verification retries, and delayed or missing link notifications.
- The driver-event suites register a Wi-Fi network manager and prove that direct scans use its operation table.
  They also check that AIROC uses synchronous join and leave results, ignores delayed duplicates
  and waits for DHCP before verifying a join. ESP32 checks cover asynchronous join failures, known disconnect
  reasons, and conservative handling of errors, unknown reasons and incomplete status data. Both suites check
  that scan bursts go directly to the station without using the network event queue.
- The recovery suite checks AIROC cleanup after interface loss, including link-event bursts, join failures with
  concurrent or delayed interface-down notifications, and late disconnect errors. Cleanup excludes joins and scans
  without advancing either generation. A dispatched scan blocks saved-network joins until the driver releases it.

These are not radio tests: RF, radio firmware, the Pico shared SPI bus, and real DHCP behavior remain untested here.
With `ZEPHYR_BASE` pointing to patched Zephyr, run the radio boundary tests with:

```sh
python -m unittest discover -s tests/firmware -p test_wifi_scan_drivers.py -v
```

These compile the scan callbacks and AIROC disconnect check with controlled radio doubles, not complete target drivers.

## Build and tooling checks

Use [firmware builds](firmware-build.md) for target commands and generated-configuration checks. Native tests do not
compile every target driver. Pico builds also regenerate the SD PIO header with the manifest-selected assembler
and compare it with the checked-in output, ignoring only the assembler version banner.

Run the firmware boundary tests without hardware:

```sh
python -m unittest discover -s tests/firmware -v
```

With `ZEPHYR_BASE` set to an initialized workspace, these include negative builds for read-only settings-partition
overlaps.

[Host and firmware tests](../../.github/workflows/host-validation.yml) runs the portable and native runtime suites
and optional-feature compile/link tests. The reusable [target builds](../../.github/workflows/firmware-build.yml)
produce the standard board and storage images.

## Target qualification

Use the [firmware qualification procedure](../validation/firmware-qualification.md) for USB, storage,
BLE, and Wi-Fi checks. See the [USB runner](../validation/firmware-qualification.md#runnable-usb-target-checks)
for installed-image checks and [runner unit tests](../validation/firmware-qualification.md#runner-unit-tests)
for software-only checks.

Builds and software tests do not flash boards, write cards, or perform fault injection. Record physical results
separately in dated [validation records](../validation/README.md#validation-records).

## ESP32-S3 RGB LED integration

The WS2812-compatible LED uses SPI2 MOSI only. Keep SPI2's output idle-low: the ESP32 default high idle level
prevents the required low reset interval. The driver sends eight-bit transfers at up to 6.4 MHz, uses a MOSI
pull-down and holds the reset interval low for 350 microseconds. The LED starts Off at low fixed intensity; a
transmission error disables control until reboot. Keep the configured pin and reported board facts aligned when
supporting another board revision.
