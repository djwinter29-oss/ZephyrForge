# Shared dashboard

Static frontend served by the Python and .NET USB hosts. Direct owns a separate frontend.

Launch it through [Python](../python/README.md) or [.NET](../dotnet/ZephyrForge/README.md).

- [Dashboard use](../README.md#connect-over-usb)
- [HTTP API contract](../../docs/reference/http-api.md)
- [Development, tests, and asset handling](../../docs/development/host-development.md#shared-dashboard)

## Board selection and status

The host discovers attached boards. Choose **Rescan** to refresh the list. The selector expands matching short
IDs to full identifiers so you can distinguish boards.

Hover or focus **Product** for board/MCU details, **Module memory** for RAM reservations and flash capacity,
**System clock** for reset cause or **Manufacturer** for card details. Click or tap to toggle; Escape closes
the details.

Malformed diagnostics show a warning. The dashboard keeps the last known storage visibility while busy or
stale; disconnecting clears detection. The page shows the age of the last successful status fetch. Failed polls
remain visible in open wireless dialogs.

Known card details remain visible during benchmarks and temporary status gaps. The dashboard marks an active
run as **Busy (benchmarking)** and labels retained stale details; neither indicates readiness for another
operation. Receiving fresh status without an initialized card clears those details.

The USB drive button changes label only after confirmed ownership and is disabled while status is stale or a
handoff is in progress. Benchmark progress gives equal weight to writing and read/verify. Rates are cumulative
averages for each phase, based on fresh reports rather than instantaneous speeds. Missing or stale values show
`--`.

## Wireless settings

In **Device information**, select a radio's checkbox to show its settings. Clearing it hides them without
losing untested drafts. Cleanup and recovery remain available.

- **Wi-Fi:** Select **Enable Wi-Fi**, enter the SSID or choose **Scan for networks**, then follow the
  [test and save steps](../../docs/guides/wireless.md#wi-fi). **Clear Wi-Fi test** clears temporary credentials,
  local network edits and a pending enable without saved credentials. The board reloads all saved settings.
- **Bluetooth:** Select **Enable Bluetooth** and generate a key if none is saved. Copy it before saving.
  Replacement is optional and takes effect only after confirmation and save. Saving with Bluetooth disabled
  permanently clears the key.

## Recovery after reconnection

An [unresolved command](../README.md#recover-after-a-timeout) survives a page reload. After a confirmed reboot,
writes remain blocked until the host observes a disconnect/reconnect, the reboot-pending flag clearing after
being set, or fresh lower uptime. If controls remain blocked after reconnection, reload the page to reconcile
with the host. Do not submit the command again.
