# Choose and use a dashboard

[Documentation](../docs/README.md) / Dashboards

All dashboards use the board's [native USB HID connection](../docs/hardware/README.md). Direct talks to the board
in the browser. Python and .NET serve the same dashboard through a local USB bridge.

| Launch guide | Choose it for |
| --- | --- |
| [Direct](direct/README.md) | No-install hosted page or local WebHID app |
| [Python](python/README.md) | Local dashboard and command-line tools |
| [.NET](dotnet/ZephyrForge/README.md) | Self-contained host with a bundled runtime |

After launch, [connect over USB](#connect-over-usb), [read status](#read-the-dashboard) or
[make changes](#make-changes). If a command times out, [check its outcome](#recover-after-a-timeout).

## Connect over USB

1. Connect the board's native management USB port, not its USB-UART bridge. Use a data-capable cable.
2. Close other management clients. Only one HID client should own a board; separate host processes can conflict.
3. Select the board in [Direct](direct/README.md#connect-a-board) or the
   [Python/.NET dashboard](web/README.md#board-selection-and-status).
4. Confirm the model, serial, firmware version, and fresh telemetry before using controls.

For startup failures, check the [UART log](../docs/guides/diagnostic-shells.md#uart).

### Linux USB permissions

From a repository checkout, run the permission helper once:

```sh
bash tools/host/hid-permissions-setup.sh
```

Without a checkout, download [the helper](../tools/host/hid-permissions-setup.sh) and run it with Bash.
It may prompt for sudo to install `/etc/udev/rules.d/99-zephyrforge-hid.rules` for `CAFE:4021`.
Reconnect the board and restart the client afterward. Run the browser and host as your regular user.
The Python/.NET checkout wrappers check permissions before starting.

## Read the dashboard

| Area | What it shows |
| --- | --- |
| Device information | Product, serial, firmware, system clock, and module memory; opens next-boot radio settings |
| Pin configuration | Console UART, storage, and card-detect pins |
| Live diagnostics | Uptime, core load, temperature, and wireless state |
| Storage | Card identity, bus speed, capacity, filesystem, ownership, and available actions |

RAM reservation is not live heap usage. Flash capacity is not free space.

If settings are invalid or unreadable, the board starts with defaults. Check the
[settings recovery rules](../docs/reference/boot-settings.md#boot-sequence) before saving or rebooting.

Unavailable values display `--`, never a fabricated zero. Stale data is not current data, and unknown card presence
is not confirmed absence. Per-core load shows Core 0 / Core 1; an unused core remains unavailable. Storage appears
once detection or initialization is known and can remain visible during a mount failure or USB ownership.

The storage clock is the value reported by firmware, not a throughput measurement. The SD profile stays Standard;
select SDMMC, SPI, or no storage when [building the image](../docs/development/firmware-build.md).
For an active ESP32-S3, the dashboards show the expected default Bluetooth name derived from its serial, or **Disabled**
when Bluetooth is disabled. Short board IDs can still appear when Bluetooth is disabled. The actual
Bluetooth name is not reported over USB and may differ, for example if the firmware uses a custom prefix.
The bridge board selector uses the same short-ID style for other boards; the full serial remains available, and
colliding short IDs are shown with their full identities.

## Make changes

Controls follow the connected board's capabilities, transport, and fresh reports. An unavailable control does not
become available merely because the physical board has that peripheral.

- **Save settings:** Open **Device information**, then use **Save&Reboot** to confirm changes, save,
  and schedule a reboot. See [radio settings and credential deletion](../docs/guides/wireless.md#save-settings).
- **Reboot:** **Reboot** / **Reboot Board** uses already saved settings, not unsaved edits. Cancel or Escape sends nothing.
- **Provision wireless:** follow [wireless setup](../docs/guides/wireless.md).
- **Use an SD card:** follow the [card export and benchmark procedures](../docs/guides/sd-card.md), including OS eject before return.
- **Set the onboard LED:** Device information offers on/off or RGB colors according to the reported LED type.
  This requires a working driver and does not save a setting.
- **Network diagnostics:** use an external client for optional [SSH diagnostics](../docs/guides/diagnostic-shells.md#ssh).

Save confirmation identifies the board and summarizes boot/radio changes and whether credentials are unchanged,
replaced, or erased. It may name the tested network but never displays passwords. Return an
exported card to firmware before saving or rebooting.

Unsaved settings and wireless edits trigger a warning before being discarded. A board change invalidates pending
action confirmations. Successful save reporting requires a matching completed result; after reconnecting, reread
configuration rather than assuming the requested state was applied.

## Recover after a timeout

A timeout or disconnect can leave a command's outcome uncertain. Keep the original client open, including
the same browser tab in Direct. Further writes stay blocked:

1. Do not submit the command again.
2. Reconnect to the same board and choose **Re-sync**.
3. Inspect the reported command result and current configuration or storage state. For a wireless save, verify
   radio switches; credentials are never returned.
4. If the state still cannot be confirmed, leave recovery unresolved.

For recovery across reloads or reconnects, follow the instructions for
[Direct](direct/README.md#recovery-in-the-browser) or the [shared Python/.NET dashboard](web/README.md#recovery-after-reconnection).
