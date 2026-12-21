# Get a board running

[Documentation](README.md) / Getting started

Already have firmware installed? Skip to [Connect with Direct](#3-connect-with-direct).

## 1. Choose your board and image

Check the exact model and connector labels in [Boards and connections](hardware/README.md).
Choose a storage variant that matches your wiring, or `none` to omit SD support. An SD-enabled image can also boot
with no card.

## 2. Install firmware

Use a [matching release image](guides/flashing.md#flash-a-release-image) if available. Otherwise,
[build from source](development/firmware-build.md) and [upload the image](guides/flashing.md#from-a-source-build).

## 3. Connect with Direct

Open [Direct](guides/dashboards/direct.md) for your firmware version. Close other management clients.
Connect a data cable to the board's native USB port, not a serial bridge or debug probe.
Choose **USB**, then **Select board**, and grant browser access.

For local, offline, or USB-bridge options, [choose a dashboard](guides/dashboards/README.md).

## 4. Verify live telemetry

Confirm the board model, serial number, and firmware version. Wait for fresh telemetry, such as a changing uptime.
An SD-enabled image can report a missing card or mount failure while board management is working.

If the browser cannot open USB on Linux, check
[HID permissions](guides/dashboard-use.md#linux-usb-permissions). For startup problems, check the
[UART log](guides/console.md#uart). Once connected, see [Wireless setup](guides/wireless.md) or
[Use an SD card](guides/sd-card.md).
