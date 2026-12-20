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

On ESP32-S3, Pico W or Pico 2 W, connect over USB and select **Device information** in Python/.NET to access the
Wi-Fi and Bluetooth settings together. Select a radio's checkbox to show its settings; clearing it hides the
settings while retaining untested local drafts. Any required Wi-Fi cleanup or recovery remains available.
In Direct, open **Board configuration** and choose **Configure…** beside Wi-Fi to provision without writing flash.

## Wi-Fi

Use a **2.4 GHz WPA2-Personal or open network with DHCP**. WPA3-SAE and enterprise networks are not supported.

1. In Python/.NET, select **Enable Wi-Fi**, enter the network name (SSID), or choose **Scan for networks** and
   select a result. In Direct, choose **Other network…** to enter a network name.
2. Enter a password if required, then choose **Test connection**.
3. Use **Save&Reboot** after a successful test to persist the credentials.

Testing does not write flash. The dashboards require a successful test of the current pair before saving;
changing either Wi-Fi field invalidates that test. In Python/.NET, **Clear Wi-Fi test** clears temporary credentials
and local network edits; a staged Wi-Fi enable without saved credentials is also cleared. In Direct, canceling reloads
flash and discards all unsaved settings, not just Wi-Fi edits.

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
In Python/.NET, select **Enable Bluetooth** and generate a key if none is saved. Copy the generated key before
saving: a saved key cannot be read back. Generating a replacement is optional and takes effect only after confirmation
and save. Clearing **Enable Bluetooth** erases the saved key when the change is confirmed and saved; it cannot be
recovered. Credentials are stored unencrypted in flash.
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
