# USB HID specification

[Documentation](../README.md) / Reference / USB HID

- [Discover the interface](#usb-interface-and-discovery), [report summary](#report-ids-and-ownership),
  [wire framing](#wire-framing) and [first reads](#connection-and-read-flow)
- Reports: [identity](#report-id-1-device-identity--capabilities), [configuration](#report-id-2-board-configuration),
  [telemetry](#report-id-3-board-telemetry), [storage](#report-id-10-storage-status),
  [benchmark](#report-id-11-storage-benchmark-status), [wireless](#report-id-12-wireless-status),
  [memory](#report-id-13-module-memory-inventory)
- Control: [request and opcodes](#set-request), [MSC](#msc-command-rules), [benchmark](#benchmark-command-rules),
  [wireless](#wireless-command-rules), [result](#get-result),
  [resource arbitration](#resource-arbitration)
- [Implement polling and validation](#host-polling-and-validation)
- [Check compatibility](#compatibility-and-versioning)

For board setup rather than protocol implementation, start with [getting started](../guides/README.md).

## Scope and conventions

This document is the project's USB HID specification for firmware and clients. It defines device discovery,
report types and byte layouts, control requests and results, wireless staging, and client validation.
The [Bluetooth LE specification](bluetooth-le.md) defines public device information; BLE does not carry management.

The **device** is the board providing the HID interface; the **host** is the client reading reports and submitting
commands. All sizes and offsets are in bytes. Payload sizes exclude the report ID. Multibyte integers are
little-endian unless stated otherwise; signed integers use two's complement. SSIDs and Control keys are raw
bytes, not NUL-terminated or hexadecimal text on the wire.

The key words **MUST**, **MUST NOT**, **SHOULD**, **SHOULD NOT**, and **MAY** are to be interpreted as described
in BCP 14 (RFC 2119, RFC 8174) when, and only when, they appear in all capitals.

[Boot settings](boot-settings.md) defines credential persistence and flash safety;
[SD storage](sd-storage.md) defines mounting and data safety;
[security boundaries](../../SECURITY.md#security-boundaries) summarize the threat model.

References to Zephyr and host libraries describe the current implementation, not additional
wire fields.

## USB interface and discovery

ESP32-S3, Raspberry Pi Pico and STM32 images expose one vendor-defined HID interface with no boot protocol. Storage-enabled
images can also expose native USB mass storage when MSC is included in the build; storage support alone does not
imply MSC. No-storage images expose HID only. There is no CDC ACM interface.
Hosts identify HID by its usage collection, not a fixed composite interface number.

| Item | Value |
| --- | --- |
| Development VID:PID | `0xCAFE:0x4021`; not a production product identity |
| HID usage page | `0xFF00` |
| HID usage | `0x01` |
| Manufacturer string | `djwinter29` |
| Product string | `ZF-` followed by serial digits 8 through 12 (older firmware uses `ZephyrForge`) |
| Serial string | Report `1` UID as 16 uppercase hexadecimal digits, in byte order |

The short product name can collide between boards; use the complete serial string to distinguish them.

Management uses the board's native **USB** connector. The **UART** is for a diagnostic shell/log output and, on the
ESP32-S3, ROM flashing; it has no HID management protocol. HID carries no CLI text, file data or SD block data.

Hosts MUST read Feature `1` before interpreting other reports or enabling commands. USB descriptors help find
the interface but do not replace validation of its product ID, report version, lengths and fields.

## Report IDs and ownership

| Report ID | Name | Type | Direction | Payload |
| --- | --- | --- | --- | ---: |
| `1` | [Device identity & capabilities](#report-id-1-device-identity--capabilities) | Feature, read-only | Host reads | 26 |
| `2` | [Board configuration](#report-id-2-board-configuration) | Feature, read-only | Host reads | 17 |
| `3` | [Board telemetry](#report-id-3-board-telemetry) | Input, read-only | Device publishes / host reads | 22 |
| `10` | [Storage status](#report-id-10-storage-status) | Input, read-only | Device publishes / host reads | 34 |
| `11` | [Storage benchmark status](#report-id-11-storage-benchmark-status), optional | Input, read-only | Device publishes / host reads | 32 |
| `12` | [Wireless status](#report-id-12-wireless-status) | Feature, read-only | Host reads | 48 |
| `13` | [Module memory inventory](#report-id-13-module-memory-inventory) | Feature, read-only | Host reads | 16 |
| `20` | [Control command & result](#report-id-20-control-command--result) | Feature, read/write | Host writes/reads | 68 |

Report `0` is unused; Report ID `14` is reserved for a removed legacy feature. Unassigned IDs have no payload or
padding. Feature `20` is the only writable report.
Read-only status does not perform an action. GET never repeats an operation, consumes a result or clears it.
Control completion acknowledges validation, completion or admission; Feature `12` reports later Wi-Fi test and
scan state. MSC handoff and benchmarking use USB-only commands.

For control tasks, jump to the [opcode table](#set-request), [USB drive handoff](#msc-command-rules),
[storage benchmarking](#benchmark-command-rules), [wireless staging and scans](#wireless-command-rules),
or [result decoding](#get-result).

### Wire framing

On the USB HID wire, each report begins with its nonzero report ID. In the tables below, offset `0` is the first
payload byte after that ID. HIDAPI buffers include the ID at index `0`. WebHID Input events provide the ID
separately; Chromium Feature reads can include it in the returned data. Adapters MUST normalize API framing
before decoding.

Some APIs add framing or fixed-size padding. Hosts MUST remove only framing documented by that API, never a
payload byte based solely on its value, and MUST validate the exact normalized payload length.
Windows may return zero-padded reports at the collection's maximum input or feature size. WebHID, HIDAPI and
HidSharp adapters normalize these buffers by report ID before decoding and reject nonzero padding. Direct
accepts a Feature report ID prefix only when the length identifies a complete report or a maximum-sized
buffer and the ID matches the request.
Feature `20` uses a 69-byte HIDAPI buffer; Feature `12` uses 49 bytes. These are control transfers, which can
span multiple 64-byte packets; they do not require oversized interrupt endpoints.

All current report layouts use version `1`, independently of firmware semantic version.

### Connection and read flow

1. Read Feature `1` and validate product, layout, length, capabilities and SRAM accounting.
2. Read Feature `2` for stored settings, reset cause and configured GPIOs.
3. Monitor Input report `3`. When storage capability bit 3 or 4 is set, also monitor report `10`, tracking
   freshness separately. Without storage, report `10` remains readable but is not published periodically.
4. Read and poll Feature `12` when wireless capability bit 7 is set.
5. Submit operations through Feature `20` and read the matching result. Monitor Feature `12` for an admitted
   Wi-Fi test or scan; control completion does not mean association or scanning has finished.

Monitor Report `11` only when capability bit 5 is set; it is absent otherwise.
Read Feature `13` only when identity extension bit 0 advertises memory inventory.

## Report ID 1: Device identity & capabilities

Read after connection. Identity and capabilities remain stable for that boot.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `1` |
| 1 | 2 | `product_id` | Product-family ID, `0x0003` for ZephyrForge |
| 3 | 8 | `device_uid` | Opaque identity bytes in USB serial-string order |
| 11 | 1 | `firmware_major` | Firmware semantic-version major |
| 12 | 1 | `firmware_minor` | Firmware semantic-version minor |
| 13 | 1 | `firmware_patch` | Firmware semantic-version patch |
| 14 | 1 | `mcu` | `1` RP2040, `2` RP2350, `3` ESP32-S3, `4` retired, reserved; never reused, `5` STM32F411, `6` STM32H753 |
| 15 | 1 | `board_model` | `0` unspecified; `1`-`8` per [board models](#board-models) |
| 16 | 1 | `capabilities_extension` | Capability bits 8-15; bit 0 advertises Report `13`; bit 1 is reserved |
| 17 | 1 | `capabilities` | Static capabilities and selected storage transport |
| 18 | 4 | `ram_total_bytes` | Internal SRAM covered by reservation accounting, not free memory or PSRAM |
| 22 | 4 | `ram_reserved_bytes` | Statically linked/reserved internal SRAM |
| **Total** | **26** | | **27 bytes including report ID** |

The discovery prefix is three bytes: version at offset `0`, product ID at offsets `1`-`2`.
Hosts MUST validate the descriptor-declared length and prefix, then the full payload before enabling commands.
An unsupported version is an explicit layout error. An unknown product MUST NOT enable this project's commands.
Product IDs identify families, not releases, MCU types or individual devices.

Format the UID as 16 uppercase hexadecimal digits in byte order; it is not an integer or a host-generated
identifier. Espressif boards use their six-byte eFuse base MAC followed by two zero bytes; the Raspberry Pi Pico
boards use the eight-byte unique ID of their flash chip.
STM32 boards use the first eight SHA-256 digest bytes of the complete twelve-byte hardware UID returned by Zephyr
(UID words 2, 1, 0 in big-endian byte order). This fingerprint is opaque, not the raw silicon UID or an
authentication secret. Unassigned MCU values remain reserved.
Clients MUST preserve the eight reported bytes for identity matching.
Unknown MCU or board-model values MAY be retained for diagnostics, but MUST NOT be guessed or corrected.
Each nonzero board model requires the MCU listed under [board models](#board-models); model `0` makes no board claim.

### Product IDs and capabilities

| Product ID | Meaning |
| ---------: | ------- |
| `0x0000` | Reserved / unspecified |
| `0x0003` | ZephyrForge |
| Other | Not a supported project identity |

| Capability bit | Meaning | Set when |
| ---: | --- | --- |
| 0 | Onboard LED control | Binary or RGB LED control is built in |
| 1 | Confirmed standalone reboot | All current images |
| 2 | Persistent boot-settings save | All current images |
| 3 | SPI storage transport | SD-over-SPI is selected |
| 4 | Native SDMMC storage transport | Native storage is selected |
| 5 | Storage benchmark | The benchmark is built in |
| 6 | USB mass-storage ownership control | MSC is built in and the USB disk registered successfully |
| 7 | Wireless capability | At least one radio is built in |

Exactly one storage capability is set in SD-enabled images; both bits are clear when storage is omitted.
If USB disk registration fails at boot, HID management continues without mass storage.
Report `2` masks next-boot radio flags to services built into the image.
Identity `capabilities_extension` bit 0 advertises Report `13`; other bits are reserved.
Hosts also accept older firmware without RGB or memory inventory. Reserved extension bit 1 was used by the legacy
Report `14`; current hosts ignore it. Unassigned extension bits MUST be transmitted as zero and ignored by hosts.
Firmware version is diagnostic information, not a substitute for capabilities.
Hosts MUST NOT offer LED, settings-save, MSC or wireless operations whose capability bit is clear. Older images that
advertise MSC only through Report `2` board flag bit 6 cannot be distinguished reliably from an MSC registration
failure and are therefore not offered MSC control by current hosts.

Bits 1 and 2 identify reboot and settings-save support. Bit 4 selects the six-signal native SDMMC layout of Report `2`;
bit 3 selects its four-signal SPI layout. When both bits are clear, the image has no SD storage; Report `2` reports
unassigned storage/card-detect pins and no MSC support, and opcode `3` is unsupported/error `4`.
Neither storage bit alone implies USB mass-storage support.
On current firmware, Report `2` board flag bit 6 mirrors MSC availability; Report `1` capability bit 6 is authoritative.
Opcode `5` flag bit 0 returns Unsupported/error `4`.
When bit 5 is clear, opcode `4` is also unsupported and Report `11` is unavailable.
Likewise, opcode `1` without bit 0, opcode `5` without bit 2 and opcodes `6`-`12` without bit 7 return
Unsupported/error `4` before argument validation.
Wireless capability does not imply that Wi-Fi is connected
or that BLE has started, and does not imply support for both radios. W builds provide Wi-Fi only:
opcode `8` (Control-key staging) returns Unsupported/error `4` before argument validation.

### Board models

| Board model | MCU | Meaning |
| ----------: | --- | ------- |
| `0` | Reported separately | No specific board identity claimed |
| `1` | `3` ESP32-S3 | Configured ESP32-S3-DevKitC-1 target |
| `2` | `1` RP2040 | Configured Raspberry Pi Pico target |
| `3` | `1` RP2040 | Configured Raspberry Pi Pico W target |
| `4` | `2` RP2350 | Configured Raspberry Pi Pico 2 target |
| `5` | `2` RP2350 | Configured Raspberry Pi Pico 2 W target |
| `6` | Retired | Retired, reserved; never reused |
| `7` | `5` STM32F411 | Configured WeAct Blackpill F411CE target |
| `8` | `6` STM32H753 | Configured NUCLEO-H753ZI target |
| `9`-`255` | Unassigned | Reserved |

The board model identifies the configured build target, not detected hardware. Check the reported capabilities
before enabling controls; a custom image can omit services available on the board.

### Firmware RAM reservation

Display **Firmware RAM reserved / total**, in KiB and optionally as a percentage. Hosts MUST reject a zero total
or a reservation greater than total. This is build accounting, not free heap, stack high-water use or runtime
memory pressure.

The ESP32-S3 board reports 524288 bytes of internal SRAM; RP2040 boards report 270336 and RP2350
boards report 532480.
STM32F411 reports 131072 bytes; STM32H753 reports its 524288-byte AXI SRAM bank, not additional SRAM/DTCM/ITCM
banks outside this image's reservation accounting.
Reservation covers statically linked RAM,
including the reserved Zephyr heap pool and thread stacks. PSRAM is separate and
is not represented by these fields. Count each reservation once; do not infer live allocations.

## Report ID 2: Board configuration

Read-only; SET is rejected. Read after connection and again after reboot or re-enumeration.
Settings reflect the current RAM cache, while GPIOs describe configured board facts. Cache values are not proof of
a verified flash record: during a save they may be in flight, and after a failed save they are defaults even if an
older record remains in flash. Use the save result to determine its outcome; after a failed or uncertain save,
reconnect after reboot to see what boot loaded.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `1` |
| 1 | 2 | Reserved legacy clock | Zero; older firmware reports its saved clock in MHz |
| 3 | 1 | `stored_sdcard_profile` | `0` Standard; other values unsupported |
| 4 | 1 | `monitor_uart_index` | Hardware UART index; `255` unavailable |
| 5 | 1 | `monitor_uart_tx_gpio` | TX GPIO; `255` unassigned |
| 6 | 1 | `monitor_uart_rx_gpio` | RX GPIO; `255` unassigned |
| 7 | 6 | `storage_gpios` | Native: CLK, CMD, DAT0-DAT3; SPI: SCK, MOSI, MISO, CS, `255`, `255` |
| 13 | 1 | `board_flags` | Flags below |
| 14 | 1 | `reset_cause` | Reset enum below |
| 15 | 1 | `led_gpio` | Configured MCU LED GPIO; `255` if unallocated or the LED is controlled by another chip |
| 16 | 1 | `card_detect_gpio` | Card-detect input in the board's GPIO encoding; `255` when unallocated or not reported by older firmware |
| **Total** | **17** | | **18 bytes including report ID** |

| Board flag bit | Meaning when set |
| ---: | --- |
| 0 | Card detect configured for storage |
| 1 | MCU LED GPIO allocated |
| 2 | Monitor UART enabled (all current boards) |
| 3 | Wi-Fi built in and SSID present for next boot |
| 4 | BLE built in and Bluetooth credential present for next boot |
| 5 | Reserved; clear |
| 6 | Native USB MSC available with explicit ownership handoff |
| 7 | LED uses RGB bitmask commands; clear for binary GPIO |

Older firmware cleared bit 7. Current hosts infer RGB only for the legacy ESP32-S3 board model, which was the
only older image with LED capability. New GPIO-capable boards report an allocated LED but leave bit 7 clear.
For Pico W, the LED capability can be set while bit 1 is clear: its LED uses the Wi-Fi chip rather than an MCU GPIO.

GPIO values are signal numbers, not physical header positions. Read the reported allocation rather than inferring
it from the board model. For physical connections see [UART and LED pins](../hardware/README.md) and
[SD pins and detection polarity](../hardware/sd-card-wiring.md).
Assigned GPIOs MUST be valid for the reported MCU/board: `0`-`48` for the ESP32-S3,
`0`-`29` for the RP2040 and
board models `4` and `5`, and `0`-`47` for an RP2350 without a board claim.
STM32 encodes pins as `16 * port_index + pin`, with A=0, B=1, etc.; display port names such as PA5 rather than GPIO5.
F411CE permits PA0-PB15 (`0`-`31`), PC13-PC15 (`45`-`47`) and PH0-PH1 (`112`-`113`).
H753ZI permits PA0-PG15 (`0`-`111`) and PH0-PH1 (`112`-`113`). `255` remains unassigned.
An enabled UART requires its index and both pins;
TX/RX MUST both be assigned or both unavailable. Native four-bit SDMMC requires all six storage pins assigned.
SPI requires its first four pins assigned and its final two slots unassigned.

Credential presence represents next-boot policy, not current link state. Defaults contain no credentials.
Without wireless capability, flag bits 3 and 4 MUST be clear.
Hosts MUST reject unsupported legacy clock values and inconsistent flags/pins. Report `3` carries the running CPU
clock; Report `10` carries storage status. The SD profile does not promise a clock rate or performance.

A successful opcode `5` returns the accepted settings and schedules reboot. During the 1000 ms grace period,
USB remains available for the result read. Hosts MUST NOT send a second reboot command or require a configuration
read before disconnect; reread Feature `2` after reconnection.

Reset values: `0` Unknown, `1` Power-on, `2` watchdog, `3` software-requested, `4` reserved recorded-fault recovery,
`5`-`255` unassigned. Hosts MUST NOT infer a reset cause from missing evidence.
The current implementation maps Zephyr hardware reset flags to `1`, `2` or `3`, otherwise `0`.

## Report ID 3: Board telemetry

Published nominally every 250 ms while HID is ready. Input GET returns a current snapshot with sequence `0`.
Temperature and CPU-load sampling pause when neither HID is configured nor a BLE client is connected; the first
active poll refreshes the cached measurements. Uptime and clock are encoded from the current snapshot.
Publication sequences wrap modulo 256 and advance only when HID accepts a submission. Sequences are not delivery
acknowledgements.

An accepted Input report remains owned by the HID driver until its completion callback or interface disconnect.
If completion has not arrived after 1000 ms, firmware marks the submission stuck and logs the fault;
`zf_usb_device_submission_stuck()` exposes that state. This deadline does not release or reuse the input buffer;
polling stops until completion or disconnect confirms release. The `zf_usb_device_submission_failures()` counter
tracks immediate submission rejections, which retain the normal bounded publication retry schedule. Neither
acceptance nor completion proves that a host application consumed the report.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `1` |
| 1 | 1 | `led_flags` | RGB mask or binary on/off state: bit 0 is On for a binary LED |
| 2 | 2 | `temperature_centidegrees_celsius` | Signed die-temperature estimate, hundredths of a degree Celsius |
| 4 | 8 | `uptime_ms` | Monotonic milliseconds since boot |
| 12 | 2 | `core0_service_load_basis_points` | Core 0 load; 10000 = 100%; `65535` unavailable |
| 14 | 2 | `core1_service_load_basis_points` | `65535`; second core not running this application |
| 16 | 4 | `system_clock_hz` | Current CPU clock, nonzero |
| 20 | 1 | `sequence` | Publication sequence, modulo 256 |
| 21 | 1 | `zephyrforge_flags` | USB and sensor-valid flags below |
| **Total** | **22** | | **23 bytes including report ID** |

`zephyrforge_flags`: bit 0 USB configured; bit 1 reserved CDC-open indication, always clear; bit 2 temperature valid;
bit 3 LED driver available; bits 4-7 zero. Unavailable LEDs transmit a zero color mask.
For an RGB LED, masks 0-7 mean Off, Red, Green, Yellow, Blue, Purple, Cyan and White. A binary LED accepts only 0
(`Off`) or 1 (`On`). Read the Report 2 RGB flag before interpreting the value as a color. Driver availability and
successful transmission do not prove an LED is fitted or the selected GPIO is correct.
USB configured means the host configured the device, not storage ownership.
When temperature-valid is clear, the temperature field MUST be zero and MUST NOT be displayed as a measurement.

Core 0 load is derived from idle-thread runtime over windows of at least 250 ms. The first sample establishes a
baseline and is unavailable; shorter requests reuse the last completed window.
This is service load, not calibrated remaining capacity. Valid values are `0`-`10000` inclusive or `65535`.
Hosts MUST reject `10001`-`65534`, not clamp them, and MUST display unavailable values as unavailable, not zero.
The reported clock is the running clock, not a requested setting. Die temperature is not calibrated ambient
temperature.

## Report ID 10: Storage status

On storage-enabled images, the worker snapshot is checked nominally every 500 ms while HID is ready. The device
publishes when its payload changes and uses a nominal 1000 ms keepalive while it remains unchanged.
Input GET returns a snapshot with sequence `0` and does not advance the publication sequence. Publication sequences
wrap modulo 256 and advance only when HID accepts a submission. Images without storage retain the report in the USB
descriptor but do not publish it periodically. It reflects the storage worker's detection, mount and ownership
state; it performs no disk I/O in the HID callback.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `1` |
| 1 | 1 | `sequence` | Publication sequence |
| 2 | 1 | `sd_flags` | Flags below |
| 3 | 1 | `component_type` | `0` unavailable; `1` SD card after hardware initialization |
| 4 | 1 | `bus_mode` | `0` unavailable; `2` SPI or `3` native SDMMC after hardware initialization, matching identity |
| 5 | 4 | `bus_clock_hz` | Configured storage bus ceiling after hardware initialization; zero otherwise |
| 9 | 1 | `speed_mode` | `0` unavailable; `1` Standard after hardware initialization |
| 10 | 4 | `block_count` | 512-byte sectors; zero unless capacity is valid |
| 14 | 16 | `cid` | Raw SD identification register in wire byte order; zero unless CID-valid |
| 30 | 1 | `filesystem_format` | Firmware mount format: enum below; current firmware clears it when unavailable |
| 31 | 1 | `msc_enabled` | Boolean: USB currently owns the medium |
| 32 | 1 | `msc_transition_pending` | Boolean: ownership request queued or storage worker busy |
| 33 | 1 | `msc_request_rejected` | Boolean: last attempted handoff failed/canceled; cleared by a successful handoff |
| **Total** | **34** | | **35 bytes including report ID** |

| SD flag bit | Meaning |
| ---: | --- |
| 0 | Storage configured |
| 1 | Presence known |
| 2 | Present |
| 3 | Hardware initialized; independent of filesystem mounting |
| 4 | CID valid |
| 5 | Capacity valid |
| 6 | Storage sample valid |
| 7 | Cleanup recovery required after failed unmount, failed-mount FatFs deregistration, or disk deinitialization |

The cleanup-recovery flag requires the configured-storage flag. Hosts must reject the flag on an unconfigured image.

An idle absent card and an inserted card whose hardware initialization failed both have zero
component/bus/clock/speed/capacity/CID fields and unknown filesystem. A hardware-initialized card with valid CID and
capacity can be reported even if mounting fails; its filesystem remains unknown. Detection errors invalidate
presence rather than claiming absence. Mount errors are logged to UART.
During USB ownership or worker activity, sample-valid is clear. Configured and cleanup-recovery flags remain valid.
Component/bus/clock/speed/capacity/CID fields MUST be zero when sample-valid is clear.

A successful hardware initialization sets bits 0-3 and 6, component type `1`, the bus mode of the advertised storage
transport, speed mode `1`, and the configured bus ceiling listed in the
[SD driver configuration](sd-storage.md#driver-and-filesystem-configuration). Capacity-valid is set only when the
sector-count query returns a nonzero count; geometry validation
failure releases the medium and reports initialization failure.
Capacity is `block_count * 512` bytes, not free filesystem space.
The retained CID supplies manufacturer ID, OEM ID, product name/revision, serial number and manufacturing date.
It is sampled during SD initialization, not recovered by filesystem access or fabricated after an error.
Only a nonzero filesystem format indicates a currently mounted firmware volume. Benchmarks require that mount;
explicit raw USB export requires initialized hardware and valid geometry, not a mount.

Hosts MUST require initialized status for valid capacity, zero capacity when invalid, and zero CID while
CID-valid is clear. Reserved flags, unsupported bus/speed values and nonboolean MSC bytes are invalid.
USB ownership or a pending transition MUST NOT coexist with a valid firmware SD sample.
Detection is debounced; a fresh report is not a guarantee against subsequent physical unplugging.

Filesystem enum: `0` Unknown, `1` FAT12, `2` FAT16, `3` FAT32, `4` exFAT.
Older firmware may not mount exFAT. A format enum does not imply support for creating that format.
There is no automatic formatting, repair or management file-transfer API.
See [SD storage](sd-storage.md) for mount lifecycle and data-safety rules.

## Report ID 11: Storage benchmark status

When capability bit 5 is set, Input `11` checks the retained benchmark snapshot nominally every 500 ms and publishes
on change, with a nominal 1000 ms keepalive while unchanged. Its payload is 32 bytes (33 including USB
report ID). When disabled it is absent from the USB descriptor.

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 1 | Layout version `1` |
| 1 | 1 | Sequence |
| 2 | 1 | State |
| 3 | 1 | Flags: bit 0 temporary file may remain, bit 1 volume mounted; others zero |
| 4 | 4 | Target bytes |
| 8 | 4 | Written bytes |
| 12 | 4 | Read/verified bytes |
| 16 | 4 | Write elapsed milliseconds |
| 20 | 4 | Read elapsed milliseconds |
| 24 | 4 | Mismatched bytes |
| 28 | 1 | Execution error |
| 29 | 1 | FatFs result |
| 30 | 2 | Zero padding |

Multibyte fields are little-endian. States: `0` Idle, `1` Queued, `2` Preparing, `3` Writing, `4` Reading,
`5` Cleanup, `6` Passed, `7` Failed, `8` Cancelled. States 1–5 are active.
Errors: `0` none, `1` busy, `2` USB owner, `3` size, `4` card unavailable, `5` insufficient space,
`6` existing temporary file, `7` I/O, `8` verification, `9` cleanup, `10` mount.
Error and FatFs result are zero outside Failed; Failed requires a nonzero error.
FatFs result is 0–19, retained for I/O/cleanup failures when available.

Target is zero or an integral MiB, at most 1 GiB; read ≤ written ≤ target and mismatches ≤ read.
Idle counters are zero; Queued has zero counters except target. Passed requires a nonzero target, complete
write/read, zero mismatches and no remaining-file flag. Hosts must reject contradictory snapshots.
Progress is `(written + read) * 50 / target` (zero for zero target).
Rates are bytes multiplied by 1000 divided by the corresponding elapsed milliseconds; zero elapsed means unavailable.
See [benchmark execution and timing](sd-storage.md#optional-storage-benchmark) for cleanup and measurement boundaries.

## Report ID 12: Wireless status

Read-only Feature `12` reports link, test, scan and staging state. Radio switches come from Feature `2`. Network
and key configuration reflect the current settings cache, not necessarily a verified flash record.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `2` |
| 1 | 1 | `wifi_state` | `0` off; `1` connecting; `2` connected; `3` failed; `4` testing/joining; `5` test joined; `6` test failed |
| 2 | 1 | `detail` | Wi-Fi/test detail enum below |
| 3 | 1 | `ble_state` | `0` off; `1` advertising; `2` connected |
| 4 | 1 | `flags` | Bit 0 network configured in cache; bit 1 Control key in cache; bits 2-3 zero; bits 4-6 identify edited SSID, password and key; bit 7 pair tested |
| 5 | 4 | `ipv4` | Display-order/network-order octets `a.b.c.d`; zero when no connected link |
| 9 | 1 | `ssid_length` | `0`-`32` bytes |
| 10 | 32 | `ssid` | Raw active/retained test SSID, otherwise cached SSID; zero-padded |
| 42 | 1 | `scan_state` | `0` idle; `1` scanning; `2` complete; `3` failed |
| 43 | 2 | `scan_generation` | Generation of current scan; zero before any scan |
| 45 | 1 | `scan_count` | `0`-`18`; zero until complete |
| 46 | 1 | `test_generation` | Zero before a test; then `1`-`255`, skipping zero on wrap |
| 47 | 1 | `staged_state` | Bit 0 edited SSID empty; bit 1 edited password empty; bit 2 edited key empty; bits 3-7 zero |
| **Total** | **48** | | **49 bytes including report ID** |

Wi-Fi detail values: `0` no reason supplied; `1` interface/radio initialization unavailable;
`2` reserved network-not-found; `3` reserved password-rejected; `4` reserved no-DHCP-address;
`5` connection timeout; `6` tested link lost; `7`-`255` reserved.
Explicit driver connection failures end the attempt without waiting for the local connection deadline.
Join reasons are not mapped to the reserved detail values, so wrong passwords, missing APs and other unclassified
driver failures may report Failed/detail `0`. A Bluetooth startup failure can appear as detail `1` in
saved-network status when no Wi-Fi detail takes precedence. This is not a dedicated BLE error field.
Hosts MUST interpret state and detail together; detail `0` does not make a Failed state successful.

Bits 2-3 of `flags` are zero.
Edit flags expose field changes and test validity, never passwords or keys.
An empty SSID also clears the password, setting bits 4 and 5.
`staged_state` bits 0-2 are meaningful only with the matching edit flags.
Pair-tested bit 7 applies to the current Wi-Fi pair, not the Control key.
Saving without testing remains allowed.

Each admitted test advances its nonzero generation, including an immediate test failure.
Keep the generation with its status; it is independent of scan generation.
SSID is not a string terminator-based field: hosts SHOULD display printable UTF-8 and escape invalid bytes/control
characters, for example `\xNN`, without changing the bytes used for comparison or restaging.

Each admitted scan clears the previous list and advances the nonzero 16-bit generation.
Completion publishes retained count; failure publishes count zero.
Use opcode `12` with that generation and an index to reject stale reads.
Features `2`, `12` and `20` are independent snapshots, not an atomic board-wide observation.

Hosts SHOULD poll Feature `12` every 500 ms during test/scan and every 2 seconds otherwise.
At three polling intervals (1.5 seconds active, 6 seconds otherwise), hosts MUST mark status stale and MUST NOT
enable operations based on its old staging flags or scan state.

## Report ID 13: Module memory inventory

This read-only Feature is available when Report `1` extension bit 0 (capability bit 8) is set.
It has a 16-byte payload, or 17 bytes including the USB report ID. Hosts MUST NOT probe it on firmware without the advertisement;
an advertised report that is absent or malformed is an explicit protocol error.

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 1 | Layout version `1` |
| 1 | 1 | Availability: bit 0 initialized PSRAM; bit 1 successful module-flash capacity read; other bits zero |
| 2 | 2 | Reserved, zero |
| 4 | 4 | LE32 detected PSRAM capacity in bytes |
| 8 | 4 | LE32 linker-reserved PSRAM bytes, including permanent heap pools |
| 12 | 4 | LE32 detected module SPI flash capacity in bytes |

An available component has nonzero capacity; PSRAM reservation cannot exceed its capacity. Unavailable
components have zero wire fields and host JSON `null`, never guessed N16R8 capacities. The inventory is sampled
at boot and remains immutable until reboot. Capacity reads do not write flash or allocate a new PSRAM workload.
Driver errors are logged; availability does not constitute physical memory qualification.

Report `1` SRAM accounting remains internal-only. Reserved RAM is linker accounting, not live allocation or
free heap. Flash capacity is physical chip size, not application image size, free filesystem space or remaining
settings capacity. The ESP32-S3 has no on-chip flash: N16R8 module flash is external to the SoC, and PSRAM is RAM.
The Pico boards have no PSRAM; their flash capacity comes from the JEDEC ID of the board's external QSPI flash.
STM32 boards have no PSRAM; internal flash capacity comes from the factory size register.

## Report ID 20: Control command & result

Feature `20` carries reboot, MSC ownership, settings-save, credential-staging, Wi-Fi test and scan commands.
SET submits one typed operation; GET returns the latest USB result. Both payloads are exactly 68 bytes
(69 including the report ID).

- [Encode a request](#set-request)
- [Transfer USB drive ownership](#msc-command-rules)
- [Start or cancel a storage benchmark](#benchmark-command-rules)
- [Stage credentials, test Wi-Fi, or scan networks](#wireless-command-rules)
- [Decode a result](#get-result)
- [Check resource arbitration](#resource-arbitration)

### SET request

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `2` |
| 1 | 1 | `transaction_id` | Host-chosen nonzero ID, echoed by GET |
| 2 | 1 | `opcode` | Assigned operation below |
| 3 | 1 | `flags` | Opcode-specific; unspecified bits zero |
| 4 | 64 | `arguments` | Opcode-specific; unused bytes zero |
| **Total** | **68** | | **69 bytes including report ID** |

Argument offsets in the following table are relative to the 64-byte `arguments` field.

| Opcode | Operation | Flags | Arguments / support |
| ---: | --- | --- | --- |
| `1` | Onboard LED state | `0` | Byte 0 RGB mask `0`-`7`, or binary `0`/`1`; bytes 1-63 zero |
| `2` | Reboot | Bit 0 confirmation required; other bits zero | All zero |
| `3` | USB MSC ownership | Enable: `0`; return: bit 0 eject confirmation required | Byte 0: `1` USB, `0` firmware; bytes 1-63 zero |
| `4` | Optional storage benchmark | `0` | Byte 0 action: `1` start, `0` cancel; bytes 1-4 LE32 size MiB; bytes 5-63 zero |
| `5` | Save settings and reboot | `0`; bit 1 accepted for compatibility; bit 0 returns Unsupported/error `4` | All zero |
| `6` | Set cached Wi-Fi SSID | `0` | Byte 0 length; bytes 1-32 raw SSID, length 1-32; remaining bytes zero. Length `0` clears network/password |
| `7` | Set cached Wi-Fi password | `0` | Byte 0 length; bytes 1-63 printable ASCII; remaining bytes zero. Length `0` selects open network, otherwise 8-63 |
| `8` | Set cached Bluetooth credential | `0` | Byte 0 length; bytes 1-63 raw credential, length 0-63; remaining bytes zero. Length `0` clears it. Current Bluetooth does not use it for authentication |
| `9` | Test Wi-Fi | `0` | All zero |
| `10` | Cancel test and discard all unsaved settings | `0` | All zero |
| `11` | Start Wi-Fi scan | `0` | All zero |
| `12` | Read Wi-Fi scan entry | `0` | Byte 0 index; bytes 1-2 scan generation; bytes 3-63 zero |
| `13` | Reserved | - | Unsupported/error `4` |
| Other | Unassigned | - | Unsupported/error `7` |

Reboot requires explicit confirmation and discards unsaved changes.
Hosts SHOULD warn when Feature `12` indicates edits.
Opcode `5` rejects nonzero arguments before saving or rebooting. Credentials for radios omitted from the image are
preserved for a later image that includes them. Save results include only built radios, matching Report `2`.
Flag bit 0 returns Unsupported/error `4` before other save-argument validation.
A 64-character hexadecimal raw Wi-Fi PSK is not supported.

### MSC command rules

Report `1` capability bit 6 advertises MSC availability. Current firmware mirrors it in Report `2` board flag bit 6.
Hosts must use the capability bit rather than the legacy board-flag fallback described above.
Opcode `3` is USB-only.
Images built without USB mass storage also return Unsupported/error `4`, even when SD storage is present.

Enable requires an initialized card with valid geometry. Return requires the user's assertion that the operating
system safely ejected the drive; firmware cannot verify native-class OS eject. Action `2` and other force-return
forms are invalid. Extra flag/argument bits are rejected.

Completed/error `0`, with zero result data, means the ownership request was admitted (or the requested owner was
already active). It does not prove media work succeeded. Report `10` then shows a pending transition and the
settled ownership or rejection. The request is canceled if the card changes before execution.
Export briefly reconnects native USB; the same UID must be selected after reconnection.
Handoff is deferred about one second, shortened to about 50 ms after the exact Feature `20` result is read.
An uncertain request MUST NOT be replayed; reconcile its result explicitly and obtain fresh storage status.

Busy/error `5`, detail `0`, means storage is already busy. Invalid/error `3` means no usable card is available.
Other backend admission failures return Failed/error `6`. See [SD ownership](sd-storage.md#usb-drive-handoff).

### Benchmark command rules

Opcode `4` is USB-only and requires capability bit 5; otherwise it returns Unsupported/error `4`.
Start action `1` requires 1–1024 MiB. Cancel action `0` requires zero size; idle cancellation is a no-op.
Flags and unused arguments must be zero. Bad layout returns Invalid/malformed; invalid size returns
Invalid/argument, detail `3`.

Completed with zero data means start/cancel admission, not a passing run. Busy details `1` and `2` identify
worker conflict and USB ownership; Failed/detail `4` identifies an unavailable card. File-existence and
free-space preflight happen on the worker after admission and can produce Failed Report `11`.
Never replay uncertain requests; explicitly reconcile Feature `20`, then obtain fresh Reports `10` and `11`.
See [benchmark safety](../guides/sd-card.md#run-a-benchmark) before confirming writes.

### Wireless command rules

Credential edits, test and scan are USB-only.
Wireless capability does not imply that either radio is currently enabled or connected.
The separate [SSH diagnostic shell](../guides/diagnostic-shells.md) has no HID switch or USB proof-signing operation.

Opcodes `6`-`8` edit the settings cache immediately; they do not write flash or reboot.
Every accepted opcode `5` writes and verifies the current cache. Its legacy bit 1 is ignored; new hosts send zero.
Refresh Features `2` and `12` after reconnection.

Changing the SSID clears the previous password. A changed nonempty SSID requires an explicit password command
before test or save; an empty password selects an open network. An empty SSID clears the password.
A nonempty password requires a nonempty SSID. Testing with no Wi-Fi edit is Invalid/detail `21`.
Edits during a test are Busy/detail `25`; edits during a scan are permitted.
Changing either Wi-Fi field invalidates the successful test; changing the Bluetooth credential does not.
Edits have no expiry. Saving without testing is permitted.
Joins time out after 30 seconds. Saved-network retries start after 5 seconds and double up to 60 seconds.
Automatic retries wait until Wi-Fi edits are saved or discarded.

Opcode `9` makes a real connection using a copy of the current cached pair, with the same association and IPv4
verification as an automatic connection. It does not write settings to flash.

Opcode `10` cancels a test and reloads the flash record, discarding all unsaved settings.
Reload runs asynchronously and may return Pending. A read or validation failure returns Failed and loads defaults;
hosts MUST report the failure rather than claiming the previous credentials were restored.
During connection cleanup, new tests and scans are Busy until disconnect is confirmed. Cleanup waits for an unfinished
connection request before issuing disconnect. This applies to automatic and explicit connections.
Link notifications trigger verification rather than deciding the outcome of a newer connection. Periodic checks
cover missing notifications. ESP32-S3 cleanup requires a disconnected, inactive or disabled interface with no
preferred IPv4 address. On AIROC, a synchronous leave also requires the radio to report no association; a cached
disconnected state alone is insufficient. Connection success requires association and a preferred IPv4 address.
If an established connection loses its preferred IPv4 address, the station allows bounded recovery before cleanup.
During a scan it leaves the scan running.
Opcode `11` completes when the scan is admitted, not when finished.
An admitted scan clears the previous list, advances its nonzero 16-bit generation and retains at most the
18 strongest unique SSIDs. Results are strongest-first; equal-strength entries follow the order in which they
reached that strength. Equal-strength duplicates retain the existing result. The scan timeout starts at admission
and includes time waiting for the radio: 10 seconds on ESP32-S3 and 15 seconds on Pico W variants.
A failed scan, including one with a malformed driver result, publishes zero results. A timeout before
dispatch releases the scan immediately. After dispatch, another scan remains Busy until the driver reports completion,
so a delayed result cannot complete a newer scan.
If the driver never reports completion, reboot is required to recover scan admission.
On ESP32-S3, the radio's scan records do not supply an SSID length, so names containing NUL bytes may be truncated
or omitted. Scan results cannot reliably identify those names; a truncated result can refer to a different SSID.
Scan during a test or another scan, test during scan, and save with edits during test/scan return Busy
with detail `25` or `26` as applicable.

Opcode `12` requires the index and generation from Feature `12`.
It returns Busy/detail `26` during scanning, Invalid/detail `22` unless the requested generation is complete,
and Invalid/detail `23` for an out-of-range entry.
Scan security bits are privacy bit 0, WPA bit 1 and RSN bit 2.
RSN identifies a WPA2/WPA3-family advertisement, not verified WPA3 support; enterprise modes are not distinguished.
Privacy without WPA or RSN means protected or unknown security, not necessarily WEP. Unknown driver security is
conservatively reported this way and does not establish that the network is protected.
Scan results contain no credentials.

Scans and tests may run without a saved SSID; an SSID controls the automatic saved-network join.
The ESP32-S3 firmware supports open and WPA2-Personal networks, not WPA3-SAE.

### GET result

GET returns the latest operation without replaying it or consuming the result.
Unused bytes MUST be zero.

| Offset | Size | Field | Meaning |
| -----: | ---: | ----- | ------- |
| 0 | 1 | `version` | Layout version, `2` |
| 1 | 1 | `transaction_id` | Latest admitted request ID; zero before any request |
| 2 | 1 | `opcode` | Latest request opcode; zero before any request |
| 3 | 1 | `status` | State enum below |
| 4 | 1 | `error_reason` | Error enum below |
| 5 | 63 | `result_data` | Opcode-specific result or rejection detail |
| **Total** | **68** | | **69 bytes including report ID** |

For Invalid, Busy or Failed, `result_data[0]` is the detail, zero if none; bytes 1-62 are zero.
For Unsupported, all result data is zero.

Successful opcode `5`: bytes 0-2 zero, byte 3 credential-derived Wi-Fi/BLE mask for built radios,
byte 4 edit mask (bit 0 SSID, bit 1 password, bit 2 Control key), bytes 5-62 zero.

Successful opcode `12`: bytes 0-1 scan generation, byte 2 index, byte 3 SSID length, bytes 4-35 zero-padded SSID,
byte 36 signed RSSI, byte 37 security bits, bytes 38-62 zero.
Other successful result data is zero.

| Status | Allowed error | Meaning |
| --- | --- | --- |
| `0` Idle | `0` | No request; ID, opcode and data zero |
| `1` Pending | `0` | Opcode `5` write or opcode `10` reload is running. Poll until a final status |
| `2` Completed | `0` | Operation finished or MSC/benchmark/Wi-Fi test/scan admitted |
| `3` Invalid | `1`, `2`, `3` | Malformed request, missing confirmation or invalid argument/state |
| `4` Unsupported | `4`, `7` | Assigned but unavailable operation, or unassigned opcode |
| `5` Busy | `5` | Conflicting operation |
| `6` Failed | `6` | Processing could not complete |

Error enum: `0` none; `1` malformed flags/unused arguments; `2` missing confirmation; `3` invalid argument/state;
`4` unavailable capability; `5` busy; `6` operation failed; `7` unsupported opcode.

| Detail | Meaning | Use |
| ---: | --- | --- |
| `0` | No additional detail | Default |
| `1` | Storage worker busy or USB-owned medium | Busy/error `5`, opcodes `2`, `5` |
| `2` | USB-owned medium | Busy/error `5`, opcode `4` |
| `3` | Benchmark size invalid | Invalid/error `3`, opcode `4` |
| `4` | Card unavailable | Failed/error `6`, opcode `4` |
| `5`-`9` | Reserved command details; Report `11` execution errors are separate | - |
| `10` | Reserved in the Feature `20` detail namespace | - |
| `11`-`15` | Reserved | - |
| `16` | Invalid SSID length | Invalid/error `3`, opcode `6` |
| `17` | Invalid password length/characters | Invalid/error `3`, opcode `7` |
| `18` | Invalid Control-key length | Invalid/error `3`, opcode `8` |
| `19` | Incomplete/unsafe credential pair | Invalid/error `3`, opcodes `5`, `7`, `9` |
| `20` | Reserved legacy expiry | Not returned |
| `21` | No eligible Wi-Fi edits | Invalid/error `3`, opcode `9` |
| `22` | Stale/incomplete scan generation | Invalid/error `3`, opcode `12` |
| `23` | Scan index out of range | Invalid/error `3`, opcode `12` |
| `24` | Reserved no-Control-key detail; not emitted by this device | - |
| `25` | Wi-Fi test active | Busy/error `5`, wireless commit `5` or opcodes `6`-`9`, `11` |
| `26` | Wi-Fi scan active | Busy/error `5`, wireless commit `5` or opcodes `9`, `11`, `12` |
| `27` | Reserved legacy commit requirement | Not returned |
| `28` | Reserved legacy BLE staging conflict | Not returned by current firmware |
| `29` | Reset already scheduled | Busy/error `5`, reset-blocked opcodes `1`-`11` |
| `30` | Settings write still in progress | Reserved; current USB SETs are rejected before dispatch |
| `31` | Save completed, but reboot scheduling failed | Failed/error `6`, opcode `5` |
| `32` | Save failed, but reboot was scheduled | Failed/error `6`, opcode `5` |
| `33`-`255` | Reserved | - |

Details are zero for Idle, Pending, Completed and Unsupported. Report `12` has a separate Wi-Fi detail namespace.
Report `11` separately uses execution error `10` for an unavailable firmware filesystem mount.

Capability gating precedes argument validation. For an assigned opcode below, Unsupported/error `4` is also a
possible result when the required capability or transport is absent.

| USB opcode | Current terminal statuses |
| --- | --- |
| `1` | Completed (queued), Invalid/error `1` or `3`, Unsupported without LED capability, Busy, Failed |
| `2` | Completed, Invalid/error `1` or `2`, Busy, Failed |
| `3` | Completed (admitted), Invalid/error `1`, `2` or `3`, Busy, Failed/error `6`, Unsupported without MSC capability |
| `4` | Completed (admitted), Invalid/error `1` or `3`, Busy, Failed/error `6`, Unsupported without benchmark capability |
| `5` | Completed, Invalid/error `1` or `3`, Unsupported without settings capability or with force flag, Busy, Failed |
| `6`-`8` | Completed, Invalid/error `1` or `3`, Busy, Unsupported without the required wireless/radio capability |
| `9`, `11` | Completed, Invalid/error `1` or `3`, Busy, Failed, Unsupported without wireless capability |
| `10` | Completed, Invalid/error `1`, Busy, Failed, Unsupported without settings capability |
| `12` | Completed, Invalid/error `1` or `3`, Busy, Unsupported without wireless capability |
| `13` | Unsupported/error `4` |
| Unassigned | Unsupported/error `7` |

Validation follows these rules:

1. Invalid report framing/type/length, version or zero transaction ID rejects SET without changing the result.
   The host MUST treat the transfer failure as authoritative, not wait for a matching result.
2. Unassigned or unsupported opcodes return Unsupported before interpreting their arguments.
   Opcode `5` flag bit 0 also returns Unsupported before save-argument validation.
3. For supported opcodes, validate flags and unused bytes, then argument ranges and confirmation.
   Credential length/content errors use details `16`-`18`; trailing nonzero bytes are malformed/error `1`.
4. Check resource conflicts before stateful preconditions: test/scan Busy precedes candidate/scan-state errors.
   For a save with edits, active test/scan takes precedence over an incomplete pair.
5. Validate operation state, including credential pairs and scan generation/index.
6. Execute the operation; failures return Failed/error `6`.

Every valid-envelope request updates the USB result slot, including invalid and unsupported operations, except
while a settings save or reload is pending or its completed result has not yet been read. In those two states, SET is
rejected at the USB transfer and leaves the result slot unchanged, including an immediate save-submission failure.
GET continues to return Pending while the operation runs;
after completion it returns the final result. That result remains in the slot until a later SET is accepted.
Reading the final result releases the SET admission gate; reading Pending does not release it.
Hosts MUST reject unknown status/error values and impossible status/error/opcode combinations, not interpret
them as success.

For opcode `5`, Completed means the settings record was written and verified and reset was scheduled. Every accepted
save attempt tries to schedule reset, even when saving fails. Failed/detail `32` means the save failed but reset
was scheduled; boot will load any valid record still present, otherwise defaults. Failed/detail `31` means the save
succeeded but reset scheduling failed. If both saving and scheduling reset fail, the result is Failed/detail `0`.
Hosts MUST reconcile settings after a failed or uncertain save and MUST NOT replay opcode `5` automatically. See
[boot settings](boot-settings.md#saving) for durability limitations.
For opcode `2`, Completed means reset was scheduled, not that the host observed reboot.
After a scheduled opcode `2` or `5` until reset, reset-blocked commands return Busy/detail `29`. Arguments and
confirmation are still validated first. Configuration Report `2` and wireless Report `12` depend on settings and
their GET transfers are rejected while the settings mutex is owned by another thread. This is temporary
unavailability, not an empty or default-valued report. Control Report `20` remains readable to poll Pending and
the terminal result. Other read-only reports do not depend on settings and remain available during the write and
after scheduling reset. Opcode `12` is a SET command, so it is rejected during a pending save or unread save result;
after that gate is released it remains available until reset. Reads and opcode `12` do not extend the reset deadline.
Failed reset scheduling leaves normal admission available. A failed flash write may still leave a valid old record
or an invalid partial record; boot validates the record before loading it.
For opcodes `9` and `11`, Completed means a test/scan was admitted; Feature `12` owns its outcome.

Hosts MUST serialize commands, use nonzero IDs `1`-`255`, and match both ID and opcode.
The device does not enforce ID uniqueness or deduplicate requests.
A later valid-envelope command replaces that transport's result, and disconnect does not clear the stored slot;
reset does. A matching ID after reconnect does not establish which client submitted it.

Timeout or disconnect can leave admission/outcome uncertain. Hosts MUST NOT automatically replay reboot or save,
or submit further writes on that transport until the uncertainty is resolved by result/device-state inspection.
GET is non-destructive and never extends or restarts an operation.

### Resource arbitration

USB callbacks use the control dispatcher under one application mutex.
USB save with edits rejects active tests/scans; editing during a test is Busy.
These conflicts are rejected, not silently queued for later.

MSC block I/O and media lifecycle work run outside the application mutex and management loop.
Reboot and settings-save return Busy/detail `1` while storage is busy or USB-owned.
The optional benchmark runs on the serialized storage worker.
Downstream filesystem users must participate in storage ownership/locking. See
[architecture](../development/architecture.md#lifecycle-and-failure-handling) and
[SD storage](sd-storage.md#safety-and-ownership).

## Host polling and validation

Hosts MUST validate report type, ID, normalized length, version, reserved fields, supported enums and cross-field
constraints. Feature `1` validates identity and memory accounting; Feature `2` validates stored profiles and board
facts; Input `3` validates sensor/load availability; Input `10` validates initialization/capacity and zeroed
unsupported fields. Unsupported layouts and failed mandatory reads are explicit errors, not zero-filled fallbacks.

Only Feature `20` is writable.
LED controls require capability bit 0 and fresh telemetry with an available driver. Completed acknowledges queued
transmission, not optical verification. Color is volatile, starts Off, needs no settings save and is never replayed
automatically after an uncertain command. LED requests are independent of storage ownership and benchmark activity.
Benchmark writes require capability bit 5, USB transport and fresh benchmark/storage state.
MSC requires Report `1` capability bit 6, USB transport and fresh, settled ownership status.
For save, leave flag bit 1 clear.
Verify the saved settings and edit mask in the completion result, reconnect to the same UID, and reread
Features `1`, `2` and `12`.

Report `10` refreshes receipt time for a worker snapshot, not a synchronous probe.
Unknown presence MUST NOT be labeled confirmed absence. No report provides a file API or safe-unplug guarantee.
When identity advertises no storage transport, benchmark or MSC capability, storage-dependent command admission
does not require Report `10`; no storage status is synthesized. Conflicting storage indications must still block.

### Input freshness

Hosts MUST timestamp valid Input reports using a monotonic clock, independently by ID.
Freshness lasts three nominal publication intervals: 750 ms for Report `3`, 1500 ms for Report `10`.
At or beyond that age, mark data stale and do not present it as current.
Before the first valid report, state is unavailable.
A valid Input GET snapshot may refresh receipt time but does not advance the publication sequence.

On suspend, mark Input data stale until new reports/snapshot reads arrive.
On disconnect, clear cached connection state. Re-enumeration does not make old values fresh;
repeat mandatory Feature reads and require new valid data before enabling operations.
Prior values MAY be shown only as explicitly historical/stale.

## Compatibility and versioning

Wireless status and control use version `2`; other reports use version `1`. An incompatible field, size, unit,
validation rule or lifecycle change
requires an affected report-version increment and coordinated firmware/host updates.
Capability-selected transports do not change the existing byte layout: native SDMMC assigns bit 4,
uses all six Report `2` pin slots and bus-mode value `3`; SPI uses bit 3, four assigned pin slots and mode `2`.
The Pico PIO host drives the same native four-bit bus and reports mode `3`.
SDIO-PIO mode `1` remains reserved. These reports retain version `1`. Current hosts accept either storage image
or a no-storage image. They reject both transport bits being set and require initialized samples to match identity.
Older native-only hosts reject SPI identities. Firmware and hosts MUST be updated together.
Hosts use capability bits and report fields to select storage transport; report version `1` alone does not imply
SPI support. Wire-layout versioning is independent of firmware semantic version and
[persistent-record migration](boot-settings.md#record-format). Hosts reject unsupported report versions instead of
falling back to a legacy layout.

## Specification history

The initial report design was adapted from the
[PicoForge USB HID specification](https://github.com/djwinter29-oss/PicoForge/blob/5e615725b22714963c2d16ed56215042e1411553/docs/reference/usb-hid.md)
at commit `5e615725b227`. This document defines the current contract; existing offsets and reserved IDs remain
unchanged.
