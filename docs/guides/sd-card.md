# Use an SD card

[Documentation](../README.md) / Guides / SD card

Use this guide to prepare a card, export it over USB, or run the optional benchmark. For driver configuration and
application integration, see the [SD storage reference](../reference/sd-storage.md).

## Before you start

- Use an SD-enabled image and follow the [wiring for your board and bus](../hardware/sd-card-wiring.md).
  Disconnect all power before changing wiring.
- Back up the card. Prepare a FAT16, FAT32, or exFAT volume on a computer; firmware never formats or repairs it.
- Power-cycle the card before changing between SDMMC and SPI images. A board reset can leave the card in SPI mode,
  and the board has no card power switch.
- Keep the card and power connected during I/O. Physical removal or power loss can corrupt the volume.

Insert the card and wait for fresh Storage status in the dashboard. Firmware mounts an inserted card at boot or
after insertion. If mounting fails, check the [UART log](diagnostic-shells.md#uart); card identity and capacity can still be
available. Capacity is the card's reported capacity, not filesystem volume size or free space.

Known card details remain visible during benchmarks and temporary status gaps. The dashboard labels an active run
as **Busy (benchmarking)** and identifies retained details when storage status is stale; neither implies readiness
for another operation. Disconnecting or receiving fresh status without an initialized card clears those details;
successful initialization refreshes them for the current card.

## Export or return a card

This needs a [USB dashboard connection](../../host/README.md#connect-over-usb) and firmware with USB mass storage
enabled. An initialized card can be exported even if firmware could not mount its filesystem. BLE cannot change
card ownership.

Current dashboards require the MSC capability in Report `1`. For older firmware that advertises only the board flag,
safely eject any exported drive and return it to firmware using a compatible older host before updating the firmware.
See the [MSC compatibility contract](../reference/usb-hid.md#msc-command-rules).

1. Choose **Enable USB drive**. The native USB device briefly disconnects and reconnects; reconnect the dashboard
   to the same board if needed.
2. Check that Storage status shows USB ownership before using the drive. An accepted command is not a completed
   handoff; if it is rejected, inspect the status and UART log before continuing.
3. When finished, **safely eject the drive in the operating system**.
4. Choose **Return to firmware**, confirm OS eject, and check the settled ownership and filesystem status.
   If the volume cannot mount, check the UART log rather than assuming it is ready.

The eject confirmation is your assertion that the host has finished with the card; firmware cannot verify that
every OS cache was flushed. There is no force-return action. Firmware and USB must never access the card together.
Return the card before saving settings or rebooting; those actions are blocked while USB owns it or storage is busy.
The USB drive button changes its label after ownership is confirmed and is disabled while storage status is stale
or a handoff is in progress.

If a command times out or the board disconnects unexpectedly, follow
[dashboard recovery](../../host/README.md#recover-after-a-timeout) instead of submitting it again.
Reinserting a card never automatically exports it to USB.

## Run a benchmark

The benchmark needs USB control, a visible benchmark action, and a volume mounted for firmware.
It never runs automatically at boot or insertion.

1. Select **Storage**, then choose **1-1024 MiB**; the dashboard defaults to **32 MiB**. Leave room for that size
   plus one [transfer chunk](../development/firmware-build.md#optional-modules).
2. Confirm the card-write warning and start the run.
3. Wait for the terminal result. Admission only queues the work; filesystem preflight can still fail.

The progress bar gives equal weight to writing and read/verify. The displayed rates are cumulative averages for
each phase, updated from fresh device reports, not instantaneous speeds. Missing or stale measurements show `--`.

The worker writes, reads, and verifies a temporary `SD:/EFTEST.BIN`, then removes it. An existing file with that name
is never overwritten or removed. Settings, reboot, and USB handoff are blocked during the run, but management reads
remain available. This causes real card writes and wear, not a read-only check or sustained-workload qualification.
For throughput accounting, see [benchmark timing](../reference/sd-storage.md#admission-progress-and-timing).

### Cancel or clean up

Cancellation stops at the next cooperative checkpoint and attempts cleanup; it is not immediate.
A failed close, cleanup, removal, or power interruption can leave `EFTEST.BIN` behind. After safely releasing
ownership, inspect the original card on a computer and remove the file manually before another run.
Do not use a replacement card to clean up an interrupted run.
