# Wireless setup

[Documentation](../README.md) / Guides / Wireless

Wireless features depend on the board:

| Board | Wi-Fi setup | Bluetooth LE |
| --- | --- | --- |
| ESP32-S3 | Scan, test, and save over USB | Public device information |
| Pico W / Pico 2 W | Scan, test, and save over USB | Not supported |
| Pico / Pico 2 | No radio | Not supported |
| Blackpill F411CE / NUCLEO-H753ZI | Not supported | Not supported |

Wi-Fi joins automatically at boot when an SSID is configured. Bluetooth starts when a Bluetooth credential is
configured, although its current public services do not use that credential for authentication.
Configured credentials are not evidence of a working connection.

Wireless Pico release artifacts are [currently withheld](../development/releases.md#component-distribution-decisions).
The default build uses the driver's Australia country setting.
Use a locally built image configured for your regulatory region before enabling W-board Wi-Fi; see the
[Pico build instructions](../development/manual-builds.md#raspberry-pi-pico-family).

## Open radio settings

On ESP32-S3, Pico W or Pico 2 W, connect over USB and use **Configure Board** under **Boot configuration** in
Python/.NET or open **Board configuration** in Direct. Choose **Configure…** beside Wi-Fi to provision without
writing flash.

## Wi-Fi

Use a **2.4 GHz WPA2-Personal or open network with DHCP**. WPA3-SAE and enterprise networks are not supported.

1. Select a scanned network or choose **Other network…** and enter the hidden SSID.
2. Enter a password if required, then choose **Test connection**.
3. Use **Save&Reboot** after a successful test to persist the credentials.

Testing does not write flash. Edits and successful tests have no time-based expiry. The dashboards require a
successful test of the current pair before saving; changing either Wi-Fi field invalidates that test.
Canceling reloads flash and discards all unsaved settings, not just Wi-Fi edits.

Manual tests and scans are available on Wi-Fi-capable boards even without boot-time credentials.
Scanning pauses an in-progress saved-network join, which resumes afterward. A test needs an IPv4 address;
association alone is not enough.
Joins time out after 30 seconds; saved-network retries start after 5 seconds and double up to 60 seconds. Scans
time out after 10 seconds on ESP32-S3 and 15 seconds on Pico W. After canceling a join, wait for disconnection
before starting another. If a scan times out without a completion result, reboot before starting another scan.

## Bluetooth LE

On ESP32-S3, Bluetooth exposes public device information when a saved Bluetooth credential enables it at boot.
The credential does not authenticate these public services. The dashboards do not provide a BLE client;
management remains USB-only.
See the [BLE specification](../reference/bluetooth-le.md) for the public services and the
[security boundaries](../reference/security.md#management-links) before connecting.

## Save settings

**Save&Reboot** persists the complete settings cache, then schedules a reboot whether writing succeeds or
fails. Each accepted save attempts to write and verify the settings record, even when values are unchanged.
Safely eject and [return an exported SD card](sd-card.md#export-or-return-a-card) before saving.
Each automatic Wi-Fi connection attempt reads the current cached SSID and password together; changing them does
not interrupt an existing connection. Automatic retries wait until Wi-Fi edits are saved or discarded.
Disabling Wi-Fi through a dashboard save clears its saved credentials; enabling it again requires provisioning
them again. Boot-time radio startup follows the saved credential presence.

The [boot settings reference](../reference/boot-settings.md) explains persistence and failure semantics.
After reconnection, check the board settings. An invalid record or read failure loads defaults.
A failed write may leave an older valid record or an invalid partial record; boot validates the record before loading
it. For a read failure, check the [UART log](console.md#uart) and investigate before saving: defaults could overwrite
an unread record.
Do not automatically retry an uncertain save.

## Troubleshooting and recovery

The driver reports a generic connection failure for both a wrong password and a missing access point. Check the
network band, SSID, password, DHCP service, and [UART log](console.md#uart).

For a timed-out command or dropped connection, follow
[dashboard recovery](dashboard-use.md#recover-after-a-timeout).

When compiled, the [SSH diagnostic shell](console.md#ssh) is reachable on a usable IPv4 connection, including
a temporary test join.

### Failed provisioning in Direct

A failed replacement test invalidates the previous tested pair. Save stays blocked until another test succeeds
or cancellation clears the temporary credentials. If cancellation fails, the dialog stays open until clearing is
confirmed.

The form shows why Save is blocked. The same eligibility checks run again when confirming an action.
