# Firmware qualification procedure

[Documentation](../README.md) / [Validation](README.md) / Firmware qualification

- **Check installed firmware:** start with the [USB runner](#runnable-usb-target-checks) for read-only diagnostics.
- **Qualify an ESP32-S3-DevKitC-1 N16R8 image:** follow the [test stages](#test-stages), including the software gate
  and manual matrices. Add results to the dated [validation records](README.md#validation-records).

For C6, Pico and STM32, start with the bounded [board-specific procedures](#adapting-checks-to-other-boards).
Approve their scope and budgets separately; the S3 procedure and results do not qualify those targets.

## Test stages

| Stage | What it covers | Record |
| --- | --- | --- |
| Software gate | Portable tests, tooling checks, and S3 storage builds | Command output and generated configuration |
| Runner safety tests | Validate the target runner without connecting to a board | Test output |
| Read-only USB checks | Reports, telemetry, and HID handle reopens | `firmware-hid-check.json` |
| Wi-Fi scans | Repeated scans and management responsiveness | `firmware-wifi-check.json` |
| Storage benchmark | Card writes, verification, cleanup, and USB responsiveness | A distinct JSON file for each size |
| Manual matrices | SD card, MSC, reconnects, and wireless lifecycle | New dated validation record |

Time depends on the selected checks and repetitions. Record the actual duration of each run.

## Agree on the test actions

For a shared bench, agree with the board owner on each state-changing or physical action before starting. Confirm
the board, ports, card, network, and test interval; agreement on one action does not cover the others.

| Action | Before you start |
| --- | --- |
| Board access | Reserve the exact board, USB and UART ports, and test interval; stop other clients and automated jobs |
| Flashing, rebooting, or saving settings | Confirm before replacing firmware, restarting the board, or changing persistent settings |
| Credential or network changes | Confirm before scanning, using the network, or changing credentials, AP state, or DHCP lease behavior |
| Card writes or MSC handoff | Use the dedicated expendable card; confirm before writing or transferring ownership to the host |
| Fault injection or power interruption | Agree separately before removing or power-cycling the card or board during a test |
| Physical USB reconnect | Agree before disconnecting and reconnecting the board's USB data cable |

## Ownership and safety prerequisites

- Use only the board and ports selected for this run. Never select an arbitrary connected board.
- Use the N16R8 image and [wiring](../hardware/sd-card-wiring.md#esp32-s3-devkitc-1-n16r8) matching the selected
  storage transport.
  Preserve 16 MB flash, 8 MB octal PSRAM, native USB pins and the native image's 10 mA SD pad drive.
- Use a backed-up, dedicated card containing only expendable test data. Prepare FAT16, FAT32 or exFAT on a computer;
  no check may format or repair a card from firmware. Before changing buses, follow the
  [card power-cycle instruction](../guides/sd-card.md#before-you-start).
- Provision any required Wi-Fi network and BLE Control key through the existing dashboards. Keep credentials out
  of logs, screenshots, command lines, and result records. Control-key authentication is not BLE link encryption.

## Prepare the run record

Record enough information to reproduce and attribute the result:

- **Image:** source revision and local changes, firmware SHA-256, frozen west manifest, SDK, generated `.config`
  and DTS. Retain the release's build-info and provenance files, including compiler and applied patch identities.
  Confirm the flashed image against the exact retained binary; a matching displayed firmware version is insufficient.
- **Hardware:** board and module revision, wiring, power arrangement, card make and model, CID, capacity, and
  filesystem.
- **Host:** OS, USB topology, browser and client versions, UART logs, and host USB logs.
- **Run:** selected checks, thresholds, counts, and duration.
- **Approval:** qualification owner, claimed board/profile/card/host combinations and enabled features,
  approved [deployment requirements](../reference/security.md#deployment-requirements) and budgets, authorized
  test actions, and the independent reviewer required for a production-qualified release. Unapproved scope or
  incomplete matrix coverage remains pending, not passed.

Retain each image's identity with its results. A configured SD clock ceiling is not a measured bus clock or throughput.
For attributed runner results, supply `--image path/to/zephyr.bin --build-info path/to/BUILD-RECEIPT.txt`
(`zephyr.uf2` on Pico). The runner verifies the image against the receipt before opening hardware and checks the
reported firmware version. Confirm the installed binary separately: this is operator attribution, not device attestation.
Evidence for one image or transport does not qualify a rebuilt image, a different profile, or another board. Re-run
affected acceptance checks after a firmware, dependency, toolchain, configuration, wiring, or card change.

Record attempted, passed, failed, and inconclusive counts, the first failure, recovery steps, and whether a file
remains.

## Stop conditions

Stop the current test and preserve logs if the board resets unexpectedly, the image or card differs from the record,
a command's outcome is uncertain, the board locks up, or data does not match. Do not retry an uncertain
state-changing command or conceal a failed run with retries. Reconcile the board and card before any recovery.

## Software gate

For qualification, complete these checks before testing the board:

1. Run the [portable C suite](../development/firmware.md#host-native-unit-tests) and the
   [SPI and no-storage report and control tests](../development/firmware.md#storage-feature-gates),
   [benchmark transfer boundaries](../development/firmware.md#benchmark-transfer-boundaries), and
   [native runtime, transport and filesystem tests](../development/firmware.md#zephyr-native-runtime-transport-and-filesystem-tests).
2. Build ESP32-S3 SDMMC and SPI images using the
   [build wrapper](../development/firmware-build.md#build-with-the-wrapper).
3. Run the [firmware tooling tests](../development/firmware.md#build-and-tooling-checks).

Inspect generated configuration: correct PROCPU target, 16 MB flash, 8 MB octal PSRAM, selected storage driver,
four-bit native bus, and both FAT mkfs options disabled. Builds and portable mocks are not physical qualification.

### Runner unit tests

Before an on-board qualification run, check the runner itself from the repository root:

```sh
python3 -m unittest discover -s firmware/tests/hardware -v
```

## Runnable USB target checks

The runner starts with [read-only HID checks](#read-only-checks). [Wi-Fi scans](#wi-fi-scans) and the
[card-writing benchmark](#storage-benchmark) are opt-in. Use [the report guide](#reading-the-runner-report)
to interpret the JSON and exit status.

For an installed-image read-only check, use a running board with USB HID management and install the
[Python host package](../guides/dashboards/python.md#install) in an active venv. Find the exact board serial in the
dashboard, then close it and any other management clients. On Linux, check
[HID permissions](../guides/dashboard-use.md#linux-usb-permissions) if needed. The read-only check works with
the installed firmware and can run with the card slot empty.

### Read-only checks

From the repository root, run the default check. It reads reports and reopens the HID handle without
sending state-changing commands.

The runner requires the storage module's periodic reports even when the card slot is empty. For a no-storage image,
use manual dashboard identity, configuration and fresh-telemetry checks instead.

```sh
mkdir -p build
python3 firmware/tests/hardware/run.py --serial BOARD_SERIAL \
  --cycles 100 --reopens 10 > build/firmware-hid-check.json
```

It requires fresh telemetry and storage reports within 5 seconds, validates reports through the existing codecs,
rejects unexpected uptime resets, and fails sampled configuration/wireless Feature reads or Input polls exceeding
1000 ms. HID handle reopens are **not** physical USB disconnect and reconnects or firmware USB-stack reset tests.

### Wi-Fi scans

On a shared bench, [agree on the scan](#agree-on-the-test-actions). Repeat scans from the repository root
while checking management responsiveness.

```sh
mkdir -p build
python3 firmware/tests/hardware/run.py --serial BOARD_SERIAL --cycles 100 --reopens 10 \
  --wifi-scans 20 --allow-state-changes > build/firmware-wifi-check.json
```

Scans must complete with the expected generation, count, unique SSIDs and strongest-first ordering.
Results exclude SSIDs, passwords, Control keys and full wireless reports.

### Storage benchmark

Use a backed-up, expendable card mounted by firmware, with enough free space for the selected size.
On a shared bench, [agree on card writes](#agree-on-the-test-actions). Start with 32 MiB from the repository root.

```sh
mkdir -p build
python3 firmware/tests/hardware/run.py --serial BOARD_SERIAL --cycles 100 --reopens 10 \
  --benchmark-mib 32 --allow-state-changes --allow-card-writes > build/firmware-benchmark-32-check.json
```

Then use 64, 256, and 1024 MiB on cards with enough free space. Change `--benchmark-mib` and use a distinct output
filename for each run. The 1024 MiB run checks USB responsiveness during a long benchmark.
The runner never formats the card, saves settings, reboots the board, or transfers the card to USB. If an operation
fails or its outcome is unclear, it stops instead of canceling or retrying it.

A passing run requires observed benchmark activity before accepting its terminal result, exact completed byte counts,
zero mismatches or errors, successful cleanup, and restoration of the original identified card's firmware mount.
If a run finishes before activity can be observed, treat it as inconclusive rather than attributing an old result.
The benchmark uses only the reserved file and safety rules in the [storage contract](../reference/sd-storage.md).

### Reading the runner report

Exit status 0 and JSON `result: passed` mean the selected runner checks passed. Use the default thresholds
first: 1000 ms for sampled reads and 900 s for benchmark completion. If you adjust them with
`--max-latency-ms` or `--timeout-seconds`, record the values.

The JSON records measured maxima and selected check counts. `checks.samples` counts baseline cycles and handle
reopens; report counters also include benchmark monitoring. Input latency includes the requested polling wait.
Schema version 2 includes `image_attribution`, with the source, image and receipt hashes when supplied, or `null`
for unattributed diagnostics. Such diagnostics alone are not image-bound qualification evidence.
Identity and command-acknowledgement Feature calls are not individually timed. The runner measures completed calls;
it cannot interrupt a HID operation blocked in the operating system. Supervise the process externally and
record a runner hang as a failure.

A nonzero exit means the run failed. Stop, preserve the output, and reconcile the board before recovery.

## SD card and USB MSC matrix

Cover native SDMMC and SPI separately, at least three representative cards across FAT32 and exFAT where supported,
two wiring and socket assemblies, and Linux, Windows, and macOS for USB MSC. Keep these proposed minimums in the record;
smaller matrices establish only the combinations actually exercised.

| Check | Procedure and proposed minimum | Acceptance |
| --- | --- | --- |
| Boot and card changes | 20 cold boots with a card and 20 without, then 20 insert, remove, and reinsert cycles at idle per combination | Correct detection and identity; stable insertion mounts within 5 s in the normal case; replacement never auto-exports |
| Sustained I/O | 10 passing runs each at 32, 64, and 256 MiB, 3 at 1024 MiB, then a 2-hour supervised workload | Exact write and read verification; no leftover file, unexpected reset, host USB reset loop or UART CRC/I/O errors |
| MSC handoff | 50 cycles of Enable USB drive, OS eject, and confirmed Return per OS, card, and transport | Admission distinguished from completed ownership; firmware unmounts before export, return remounts the same card, HID recovers within 15 s |
| MSC data integrity | While exported, use OS-native file copy and hash checks on expendable files; safely eject before return | Hashes preserved; no concurrent firmware filesystem access; successful remount after return |
| Busy and no-medium regression | Monitor host USB logs during the 1024 MiB benchmark while the unexported LUN is probed | Prompt no-medium responses; no repeated ~33 s USB reset loop; management reads meet the recorded latency threshold |
| Detected removal during work | Remove the dedicated card during a write, read, or ownership transition; repeat 5 times per phase | Run fails visibly, access is revoked, uncertain commands are not replayed; replacement is not used for cleanup or auto-export |
| Fault recovery | Preserve logs and inspect or recover the volume on a computer; reinsert or power-cycle the card if reinitialization fails | Record recovery steps; firmware does not format or repair the card, and the report does not claim an unverified benchmark pass |

Removal or power loss can corrupt FAT; passing a fault-injection test does not mean writes are atomic or the volume
will remain undamaged.
Record a retained `EFTEST.BIN` as cleanup evidence; only the operator may remove it from the original card after
safe ownership release. A failed cleanup is not a successful benchmark. Power-loss tests need separate approval.
The single-copy settings save is not power-loss atomic.

## USB, BLE, and Wi-Fi lifecycle stress

| Check | Procedure and proposed minimum | Acceptance |
| --- | --- | --- |
| Settings-save responsiveness | Save known recoverable settings while measuring save response and concurrent diagnostic-read delay; repeat over each supported management transport | Meet the applicable approved [resource and responsiveness budgets](#resource-and-responsiveness-budgets); record both admission and terminal-result timing |
| Physical USB reconnect | 50 USB data-cable disconnect and reconnect cycles at idle, retaining UART logs | Same identity; no unexpected board reset; HID reports return within 15 s and remain responsive |
| BLE reconnect and authentication | With Direct, 50 connect, unlock, read, and disconnect cycles; test MTU 23 and a larger negotiated MTU where the central allows it | Advertising resumes; each new connection is locked; old session proofs are unusable; long reads have consistent report layouts |
| BLE and USB coexistence | Read diagnostics through both transports for 30 minutes; designate only one state-changing client | No mixed or stale long-read snapshots, unexpected resets or ownership changes; recorded management latencies remain within the selected limits |
| Wi-Fi recovery | 20 saved-network reconnects after disabling and re-enabling the AP; exercise unavailable-network and wrong-password tests, then cancel explicitly | Failure visible; scan/test generation preserved; saved-network retry resumes; no credential disclosure |
| DHCP renewal | Use an AP configured with a short lease; observe at least 3 lease renewals | Connectivity and management recover without reboot; address/state changes match observations |
| RF coexistence and soak | Run Wi-Fi traffic, BLE reads and USB monitoring for 2 hours, including 20 scans and a long storage run | No reset, stuck test or scan, exhausted connection resources, or persistent transport outage |

## Resource and responsiveness budgets

For the first bounded S3 N16R8 candidate, use the following acceptance budgets. They are release gates to measure,
not claims about already observed hardware. A deployment needing different limits must approve and record them before
testing, rather than relax them after a failure.

| Measurement | Candidate acceptance |
| --- | --- |
| Completed management read or command acknowledgement | At most 1000 ms under the supported concurrent workload |
| Settings save | Admission acknowledgement within 1000 ms; a terminal result within 5 s |
| Application mutex | Outermost hold at most 100 ms; record acquisition-wait peak separately |
| Thread stacks, including interrupt stacks where measurable | At least 20% and 256 bytes unused at the observed high-water mark |
| Each relevant heap/allocator class | Minimum free space at least 10% and 4096 bytes; no allocation failure |

Exercise storage writes/verification, MSC probes, simultaneous USB/BLE reads, settings save and Wi-Fi scan/recovery
within their permitted ownership combinations. Record linker region use separately: PSRAM capacity is not proof of
internal/DMA heap headroom. Heap totals do not establish the largest contiguous allocation.

From the repository root in the pinned workspace, build an instrumented S3 image:

```sh
west build -b esp32s3_devkitc/esp32s3/procpu firmware -d build/s3-resource-qualification -- -DZEPHYR_TOOLCHAIN_VARIANT=zephyr -DCONF_FILE="prj.conf;boards/esp32s3/board.conf;qualification.conf" -DDTC_OVERLAY_FILE="boards/esp32s3/board.overlay;boards/esp32s3/storage/sdmmc.overlay"
```

This adds Zephyr's periodic thread analyzer, heap high-water statistics and application-mutex timing without changing
wire layouts. New mutex peaks are logged after unlocking; recursive acquisitions do not restart the outer hold timer.
Capture UART output throughout the workload, not only at boot. With an authorized debug probe and the target halted,
use `sys_heap_array_get()` and `sys_heap_runtime_stats_get()` to inspect registered heaps and their
`free_bytes`, `allocated_bytes`, and `max_allocated_bytes`. A full 16-entry registry is incomplete evidence until its
capacity is increased and all relevant heaps are accounted for. Include vendor/private allocators separately.

Record the instrumented image hash and configuration. Instrumentation changes memory use and scheduling; repeat
latency and recovery checks on the uninstrumented candidate image and record its separate hash.
Build commands do not authorize installation, debugging, or physical fault tests.

Settings saves erase, program, and verify flash on a dedicated work queue outside the application mutex. USB and
BLE report Pending while the write runs; BLE clients poll for a terminal result. The main loop wakes on module
events and the earliest armed deadline, waiting indefinitely when none is armed; this is not a response-time guarantee.
Capture the [flash-operation timing entry](../reference/boot-settings.md#saving) with host measurements; it excludes
lock wait and full transport-response time.

Use UART logs and Direct for manual BLE observations. The USB runner is not a BLE central; it cannot qualify MTU
handling, RF, physical USB re-enumeration, or DHCP renewal. Longer soaks, temperature and power variation, flash
endurance, and RF, EMC, and regulatory qualification remain separate product work.

## Adapting checks to other boards

Use the shared [action approvals](#agree-on-the-test-actions), [run record](#prepare-the-run-record) and
[stop conditions](#stop-conditions). Approve target-specific resource and response budgets before testing; the
[S3 budgets](#resource-and-responsiveness-budgets) are a starting proposal, not inherited target approval.
Run portable, native and tooling checks from the [firmware development guide](../development/firmware.md), then build
the exact target/profile. A passed row qualifies only the recorded image, features, board, card and hosts.

For resource measurements, use the selected target's [manual build command](../development/firmware-build.md#manual-workspace-setup)
in a fresh build directory, preserving its board, configuration and overlays and adding
`-DEXTRA_CONF_FILE=qualification.conf`. Capture analyzer/heap/lock evidence as described in the
[resource procedure](#resource-and-responsiveness-budgets), then repeat acceptance on the uninstrumented image.

### ESP32-C6 BLE-only candidate

Start with the N8 board's BLE-only, no-storage profile to separate commissioning and management from Wi-Fi and card
qualification. In an initialized workspace, build from the repository root:

```sh
bash tools/firmware/build.sh --board esp32c6 --storage none --without wifi --without temperature
```

Confirm the generated configuration retains BLE management, disables Wi-Fi and storage, and describes 8 MB flash.
After separately authorized [flashing](../guides/flashing.md#from-a-source-build), perform
[initial commissioning](../guides/esp32c6-commissioning.md). Retain image attribution and the verified commissioning
outcome without keys or settings readbacks. The USB runner cannot manage C6.

Use Direct as the BLE central, closing other state-changing clients. Record its OS/browser, connection parameters,
negotiated MTU and UART logs. Execute the BLE reconnect/authentication minimums in the
[lifecycle matrix](#usb-ble-and-wi-fi-lifecycle-stress), validate against the
[BLE contract](../reference/bluetooth-le.md), and execute the following target-specific checks:

| Check | Procedure | Acceptance |
| --- | --- | --- |
| Commissioning and identity | Cold boot before commissioning, commission once with the approved utility, then boot and connect through Direct | No advertising before a key is saved; verified commissioning enables management; MCU, board, flash and firmware identity match the retained image |
| BLE session and long reads | Connect, unlock and read each available report at MTU 23 and a larger negotiated MTU; reconnect and retry an old session proof | New sessions are locked; old proofs are rejected; long reads preserve one snapshot and correct report layouts |
| Clock and save | Save each supported clock profile, observe admission and terminal result, then permit its reboot and read running-clock telemetry | Approved response budgets met; saved policy and reported running clock agree after boot; unsupported profiles are refused without changing settings |
| Feature admission | Attempt storage, benchmark and Wi-Fi operations omitted from this image | Unsupported operations are refused; no false success or unavailable-feature state transition |
| Event-driven responsiveness | After an idle period, read diagnostics and issue an admitted command; repeat during settings save and reconnect work | Event-to-response latency meets the approved budget without depending on periodic polling; diagnostic reads remain available |
| Settings interruption | With separate approval, interrupt an expendable settings save during erase/program; retain UART and connection observations | Valid saved settings or complete defaults, never partially accepted policy; defaults leave BLE off until explicit recovery; an uncertain save is not replayed |
| Resource and soak | Run repeated BLE reads, reconnects and permitted saves for the approved soak interval; measure stacks, allocators and lock peaks | Target-approved resource/latency limits met with no unexpected reset or persistent outage; final uninstrumented image checked separately |

If interruption prevents management or commissioning, stop for maintainer-approved recovery. Do not erase a settings
sector or rerun provisioning to manufacture a passing result.

An SD-over-SPI extension requires a separately built `--storage sd-spi` image with the
[C6 wiring](../hardware/sd-card-wiring.md#esp32-c6-devkitc-1-n8) and its own boot/card/mount matrix. C6 has neither
HID benchmark control nor USB MSC; write/endurance qualification needs an approved exerciser and is not established
by read-only card reports. Wi-Fi qualification also needs an approved configuration/provisioning workflow and its
own recovery/coexistence tests. Neither extension is included in the BLE-only claim.

### Pico-family USB candidate

Select one exact board (`pico`, `pico_w`, `pico2` or `pico2_w`) and qualify each claimed storage profile separately.
For example, build the non-wireless Pico's PIO storage image:

```sh
bash tools/firmware/build.sh --board pico --storage sdmmc
```

Use `--storage sd-spi` or `--storage none` for a distinct image, and retain each image's receipt and configuration.
Verify the MCU/board identity, configured flash and fixed CPU clock, USB HID, and selected storage driver. Settings
save is absent from default Pico images; enabling it creates another claim requiring flash/persistence qualification.
For W boards, retain the [vendor distribution gate](../development/releases.md#component-distribution-decisions).
Do not distribute a test image merely because it compiled.

After separately authorized [UF2 flashing](../guides/flashing.md#from-a-source-build), connect the selected board's
native USB data port. Use the [Pico wiring](../hardware/sd-card-wiring.md#raspberry-pi-pico-family), including driven
active-high card detection and the native bus pull-ups. Do not inherit S3 pin or pad-drive assumptions.

| Check | Procedure | Acceptance |
| --- | --- | --- |
| USB and identity | Run the applicable read-only USB checks, using manual dashboard checks for a no-storage image, then the physical USB reconnect minimums in the lifecycle matrix | Stable UID/board/image attribution; fresh valid reports; no unexpected reset; approved response and reconnect limits met |
| Boot and storage profiles | For each claimed board/bus/card combination, execute the boot/card-change rows of the SD matrix; check no-storage separately | Correct bus and mount state; no formatting; absent storage capabilities refused; no automatic export on replacement |
| PIO or SPI I/O and MSC | Execute the applicable sustained-I/O, handoff, OS-copy/hash and busy/no-medium rows of the SD matrix | Exact verification and cleanup; no firmware/host ownership overlap; no persistent USB reset loop |
| Removal and uncertain write | With separate fault approval, interrupt write/read/handoff phases, including a transfer error where a write may have partially reached the card; inspect the original card on a computer | Failure visible; no uncertain write replay; replacement never used for cleanup; retained file and recovery steps recorded |
| Feature admission and settings | Check omitted radio/settings capabilities; if settings save was explicitly enabled, execute its approved save/interruption matrix | Unsupported commands refused without false success; optional persistence behavior qualified independently |
| Resource and idle responsiveness | Measure stack/allocator/lock peaks under USB reads and permitted storage work, and read after idle with no polling-cap assumption | Target-approved budgets met; no allocation failure or unexpected reset; repeat on the final uninstrumented image |
| W-board Wi-Fi extension | On an approved network and separately identified W image, exercise scan, temporary join/cancel/expiry, lease and repeated-operation soak checks while monitoring USB | Correct generations and explicit recovery; expected join expiry distinguished from outage; no credential disclosure or persistent USB/radio outage; non-W results are not inherited |

Use the [SD matrix](#sd-card-and-usb-msc-matrix) and [lifecycle matrix](#usb-ble-and-wi-fi-lifecycle-stress) for their
procedures and proposed minimums, omitting only features explicitly outside the approved claim. The PIO and SPI
images, RP2040 and RP2350 boards, and W/non-W boards each need separate recorded results. Inspect or recover a
damaged volume on a computer; firmware must not repair it or replay an uncertain higher-level command.

For W radio checks, follow the [temporary-join workflow](../guides/wireless.md#wi-fi) and use an image configured
for the approved [regulatory region](../development/firmware-build.md#raspberry-pi-pico-family). Saved-network and
reboot-persistence tests apply only if settings save was explicitly enabled and separately qualified.

### STM32 USB candidates

Identify Blackpill F411CE or NUCLEO-H753ZI and qualify each claimed `sdmmc`, `sd-spi`, and `none` image separately.
Run the STM32 native boundary tests and retain the target image, receipt, configuration and flash limits before
separately authorized [SWD flashing](../guides/flashing.md#stm32-images).
Use the [STM32 wiring](../hardware/sd-card-wiring.md#stm32-targets), including external native CMD/data pull-ups
and active-low detect. Verify USB on the MCU connector, UART pin allocation, stable UID, actual CPU clock and
main-bank SRAM accounting in Python, .NET and Direct.

Apply the SD/MSC and USB reconnect matrices above with target-approved response/resource budgets and multiple cards.
Include boot-present, boot-absent, insertion/removal, failed mount, handoff/return and OS-copy/hash checks; `none`
must refuse storage commands without exposing a LUN. With separate fault approval, test missing transfer completion
and stuck card-ready recovery: report a bounded error, never replay an uncertain write, and require explicit
reconciliation before another state-changing command. Measure the physical bus clock rather than infer it from
the reported configuration.

Wi-Fi/BLE and LED tests are not applicable. Settings saving is absent by default; an opt-in writer requires its
own erase/program/interruption and endurance qualification for the 128 KiB settings sector. Neither board inherits
the other's flash, interrupt, cache, USB, pin or timing evidence.
