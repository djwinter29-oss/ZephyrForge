# SD storage and ownership

[Documentation](../README.md) / Reference / SD storage

Storage-enabled images use Zephyr disk access and FatFs to mount an existing volume at `/SD:` (disk name `SD`).
Firmware owns the card until the user explicitly hands it to USB mass storage on a board that supports it.
There is no automatic formatting or runtime bus fallback.
See [qualification gaps](../validation/README.md) for tested card and wiring combinations.

This is an SD memory-card interface, not an SDIO peripheral/function API.
Select the controller and optional modules through the [build guide](../development/firmware-build.md).
For preparation, dashboard actions, OS eject, and manual cleanup, use [Use an SD card](../guides/sd-card.md).

- [Driver and filesystem configuration](#driver-and-filesystem-configuration)
- [Mount lifecycle](#boot-and-runtime-mount-lifecycle)
- [USB ownership transitions](#usb-drive-handoff)
- [Benchmark execution](#optional-storage-benchmark)
- [Application integration and safety](#safety-and-ownership)

## Pin allocation

Use the [SD-card wiring guide](../hardware/sd-card-wiring.md) for physical allocations and
[Report `2`](usb-hid.md#report-id-2-board-configuration) for their wire encoding. A downstream wiring change MUST
keep hardware configuration and reported allocation consistent; validate the new allocation before use.

## Driver and filesystem configuration

| Layer | ESP32-S3-DevKitC-1 N16R8 | Raspberry Pi Pico boards |
| --- | --- | --- |
| Native image controller | Espressif SDHC slot 0, compatible `espressif,esp32-sdhc-slot`, four-bit bus | ZephyrForge PIO SD host on PIO1, compatible `zephyrforge,rpi-pico-pio-sdhc`, four-bit bus |
| SPI image controller | SPI3, compatible `zephyr,sdhc-spi-slot` | SPI0, compatible `zephyr,sdhc-spi-slot` |
| Native Kconfig driver | `CONFIG_SDHC_ESP32` | `CONFIG_ZF_SDHC_RPI_PICO_PIO` |
| Requested native ceiling | 40 MHz | 50 MHz; the PIO divider limits actual clock to one quarter of the SoC clock |
| Requested SPI ceiling | 25 MHz | 25 MHz |
| Native image pads | [SDMMC pad drive](../hardware/sd-card-wiring.md#esp32-s3-devkitc-1-n16r8) | Default drive; Schmitt-trigger inputs |

Requested ceilings are not measured clocks or throughput. ESP32-S3 and Pico native images and all SPI images use
`zephyr,sdmmc-disk` with GPIO/pinctrl, disk access, the SDMMC disk driver, the filesystem API and FatFs.
SPI images select `CONFIG_SPI_SDHC`. Both `CONFIG_FS_FATFS_MOUNT_MKFS` and `CONFIG_FS_FATFS_MKFS` are disabled
to prevent automatic formatting on mount failure and explicit FatFs mkfs calls.

STM32 native images instead use Zephyr's `st,stm32-sdmmc` disk controller (`CONFIG_SDMMC_STM32`), with disk name
`SD`, four-bit transfers and the same FatFs/ownership services. The generic STM32 SDHC SDIO-I/O driver is not used.
The approved STM32 patch provides raw CID reporting and bounded transfer/card-ready waits. Completion timeout
is 1 second plus 250 ms per block, capped at 30 seconds; card-ready polling is bounded to 1 second.
Timeouts fence data/IDMA requests, deinitialize the controller, invalidate media and return an error without replay.
Both STM32 native images use interrupt transfers, not DMA; H753 enables hardware flow control.
Their configured transfer clock is 24 MHz from a 48 MHz PLLQ source. SPI1 images request 25 MHz through the shared
generic SPI SD stack. No-storage images include neither path.

### Pico PIO resources

The Pico native host is ported from PicoForge's PIO SDIO engine and implements the standard Zephyr SDHC API, so the
same SD stack, disk and filesystem layers run above it. It owns PIO1, using two state machines and the instruction
memory, which it reloads between reads and writes, plus one DMA channel claimed through pico-sdk. It cannot be
enabled together with Zephyr's RP DMA driver, which does not coordinate channel claims with pico-sdk.
RP2040 native storage builds default to speed optimization rather than size optimization, including the SDK's C
library. Debug and coverage builds retain their respective optimization defaults.

### Clock negotiation

The generic Zephyr SD stack starts native SDMMC with a one-bit bus at the probing clock and negotiates capabilities.
Cards that accept High Speed mode can use the board's native ceiling; cards without that support remain at the
legacy clock, at most 25 MHz requested. When both card and host support four-bit native transfers, the patched
Zephyr SD stack selects four bits independently of High Speed.
The ESP32 driver divides a 160 MHz source: a 25 MHz request produces about
22.9 MHz, while 40 MHz is exact. Requesting 50 MHz would still select 40 MHz with this driver.
The Pico host divides the system clock: High Speed runs at up to one quarter of it, and a 25 MHz legacy request
produces 25 MHz on both RP2040 and RP2350. Both
[build clocks are overclocked](../hardware/README.md#raspberry-pi-pico-targets).
There is no UHS/1.8 V mode or automatic clock reduction after CRC errors.
Read and initialization-command retries follow Zephyr's configured limits. SD writes are submitted once on every
storage profile: a failed or timed-out transfer may already have accepted blocks, so it is not automatically replayed.
A card's write-speed class does not determine its negotiated bus clock.
Keep the configured ESP32-S3 pad drive and qualify writes on the actual wiring; if higher-speed operation is unreliable,
set `max-bus-freq = <25000000>` in the native board overlay and rebuild rather than replaying failed writes.
On the Pico boards that setting withdraws High Speed while retaining four-bit transfers when supported.
The STM32 HAL-backed native disk path separately initializes the card and configures four-bit, standard-speed
24 MHz transfers; it does not depend on the generic stack's High Speed widening rule.

## Boot and runtime mount lifecycle

Storage is initialized after boot settings and telemetry initialization. Its worker starts after
the management transports, so card detection and mounting do not delay USB or BLE startup. An inserted boot-time card
is mounted after the worker starts; startup continues after a logged mount failure.

A separate worker polls card detection nominally every 50 ms and requires 100 ms stable insertion. Insertion, including
insertion after startup, mounts the existing FAT volume. Failed initialization/mount attempts retry every
2 seconds after the previous attempt completes while a card is detected. Successful hardware initialization requires a
nonzero sector count and 512-byte sectors; failed geometry validation releases the medium rather than advertising
usable storage.
Hardware metadata is collected before mounting. A failed mount leaves the initialized card's CID, capacity and
configured bus facts available, with filesystem format unknown. Retries clean up the previous filesystem registration
and disk references before reinitializing.

An observed removal, even shorter than the debounce period, invalidates current card facts and revokes USB ownership.
GPIO removal events remain latched while an exclusive job occupies the worker. Reinsertion cannot make replacement
media available to that job; the worker invalidates the old owner and remounts before admitting further operations.
Absence is confirmed after 100 ms stability; raw absence already rejects USB I/O before the worker handles it.
Replacement mounts for firmware and **never automatically re-exports** to USB.
Card-detect read errors are logged, invalidate presence and media facts, and revoke USB access; recovery requires
stable detection before remounting. No operation formats or repairs a card.

Unmount failure or failed-mount FatFs deregistration prevents granting another owner; later initialization retries
the failed cleanup step before deinitializing the disk. The Zephyr forced disk deinitialization API resets disk
references but does not propagate the driver's deinitialization result, so cleanup is not a verified hardware
reset. Report `10` retains `cleanup_required` until a later close/open succeeds. Power-cycle a card if it cannot be
reinitialized.

## USB drive handoff

USB export is optional: an image without MSC retains firmware-side mounting but exposes no LUN or handoff command;
see [module selection](../development/firmware-build.md#optional-modules).
Export requires initialized hardware and valid geometry, not a mounted filesystem. Firmware unmounts FAT before
exporting raw 512-byte sectors. Return revokes USB access before remounting FAT.
While firmware owns the card, including during transitions and benchmarks, the LUN reports no medium and rejects
proxy I/O rather than holding host commands until storage work finishes. Re-enumeration waits for ownership to
settle; failed detach or reattach attempts are retried.

[Report `10`](usb-hid.md#report-id-10-storage-status) exposes ownership, transition state, and failure.
The [USB control contract](usb-hid.md#msc-command-rules) defines OS-eject confirmation, deferred execution,
admission versus completion, and uncertain-command recovery.
Native software tests exercise the production FatFs benchmark adapter on a RAM-backed disk and the production MSC
disk callbacks with simulated storage and USB boundaries. They do not qualify physical SD signaling, the USB
controller, or host operating-system recovery.

## Optional storage benchmark

The optional benchmark runs on the storage worker.

The worker writes a deterministic pattern to `SD:/EFTEST.BIN`, closes it, reads and verifies it, then removes the
file. An existing file of that name is never overwritten or removed. The volume must already be mounted for firmware.
Free-space checks reserve the requested size plus one
[configured chunk](../development/firmware-build.md#optional-modules). The final transfer is shortened to match
the file length exactly. The internal-RAM buffer is aligned for the block driver so full chunks remain eligible
for direct DMA rather than sector-sized bounce transfers.
On RP2040 with SSH enabled, the buffer is allocated from the shared system heap for the duration of a run.
If allocation fails, the benchmark reports an I/O failure before creating the file. This temporary heap use
reduces memory available to Wi-Fi and SSH and is not reflected in linker-unallocated RAM.

### Admission, progress and timing

File-existence and free-space checks run after queued admission, not in the command callback.
Firmware storage samples are invalid during the run; settings, reboot and MSC handoff are blocked. Management
remains responsive while the worker performs storage I/O. [Report `11`](usb-hid.md#report-id-11-storage-benchmark-status)
defines progress, throughput, and terminal results; [benchmark command rules](usb-hid.md#benchmark-command-rules)
define admission.

Write timing includes pattern generation, file allocation, writes and final close/sync. Read timing includes reads,
verification and final close. Throughput is completed bytes divided by elapsed time, not a bus-frequency estimate.
A zero elapsed time produces unavailable throughput (`--`), not a fabricated rate.

### Cancellation and cleanup

Cancel requests stop at the next cooperative checkpoint and attempt cleanup. Short/failed I/O is never replayed.
Observed removal stops further access to that media, including close/unlink; replacement media is not used for cleanup.
A failed close or cleanup can leave `EFTEST.BIN` behind; follow the
[operator cleanup procedure](../guides/sd-card.md#cancel-or-clean-up).

## Safety and ownership

Application code must respect the same ownership boundary as management commands:

- Firmware and USB have exclusive ownership; they never mount/access the same medium concurrently.
- Downstream filesystem users must participate in ownership serialization, handle the worker's cancelled-before-start
  callback without performing I/O, check every return value and close/sync files before handoff. Keep blocking storage
  work out of the management loop and application lock.

Detection cannot prevent physical removal or make writes atomic. There is no implemented power-loss recovery or
sustained-recording guarantee. Follow the [card handling precautions](../guides/sd-card.md#before-you-start) before
using real media.
