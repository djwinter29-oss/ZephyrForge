# Wireless setup

[Documentation](../README.md) / Guides / Wireless

Wireless features depend on the board:

| Board | Wi-Fi setup | Bluetooth LE |
| --- | --- | --- |
| ESP32-S3 | Scan, test, and save over USB | Public device information |
| Pico W / Pico 2 W | USB-controlled scans and temporary joins | Not supported |
| Pico / Pico 2 | No radio | Not supported |
| Blackpill F411CE / NUCLEO-H753ZI | Not supported | Not supported |

Radio switches default to enabled where supported. Wi-Fi needs saved credentials for an automatic boot-time join;
BLE advertises public information without a key. An enabled switch is not evidence of a working connection.

A default Pico W or Pico 2 W image reads settings at boot but cannot save them. Wi-Fi credentials entered in the
dashboard stay in RAM and are discarded on cancellation, expiry, or reset. Wireless Pico release artifacts are
[currently withheld](../development/releases.md#component-distribution-decisions). The default build uses the
driver's Australia country setting.
Use a locally built image configured for your regulatory region before enabling W-board Wi-Fi; see the
[Pico build instructions](../development/manual-builds.md#raspberry-pi-pico-family).

## Open radio settings

On ESP32-S3, Pico W or Pico 2 W, connect over USB and use **Configure Board** under **Boot configuration** in
Python/.NET or open **Board configuration** in Direct. Choose **Configure…** beside Wi-Fi to provision without
changing the next-boot switch.

## Wi-Fi

Use a **2.4 GHz WPA2-Personal or open network with DHCP**. WPA3-SAE and enterprise networks are not supported.

1. Select a scanned network or choose **Other network…** and enter the hidden SSID.
2. Enter a password if required, then choose **Test connection**.
3. If the image supports settings save, use **Save&Reboot** after a successful test to persist the credentials.
   Default Pico W and Pico 2 W images support temporary joins only; their opt-in settings writer is unqualified.

Testing does not write flash. Staged credentials expire after ten minutes; canceling discards them and returns
to the saved network. Save a successful pair before expiry or test it again. The dashboard requires a successful
test before saving.

The Wi-Fi boot switch controls automatic joining, not manual tests or scans. Scanning pauses an in-progress
saved-network join, which resumes afterward. A test needs an IPv4 address; association alone is not enough.
Joins time out after 30 seconds; saved-network retries start after 5 seconds and double up to 60 seconds. Scans
time out after 10 seconds on ESP32-S3 and 15 seconds on Pico W. After canceling a join, wait for disconnection
before starting another. If a scan times out without a completion result, reboot before starting another scan.

## Bluetooth LE

On ESP32-S3, enable or disable Bluetooth in board configuration and choose **Save&Reboot**.
The dashboards do not provide a BLE client; management remains USB-only.
See the [BLE specification](../reference/bluetooth-le.md) for the public services and the
[security boundaries](../reference/security.md#management-links) before connecting.

## Save settings

**Save&Reboot** commits boot settings and staged credentials, then schedules a reboot. Changed settings are written
and verified; an unchanged save does not access flash or repair an erased or invalid record.
Safely eject and [return an exported SD card](sd-card.md#export-or-return-a-card) before saving.
Radio switches and saved credentials take effect at the next boot. Disabling Wi-Fi in a successful dashboard save
clears its saved credentials; enabling it again requires provisioning them again. Bluetooth has no credentials.
Dashboard saves can change radio switches.

The [boot settings reference](../reference/boot-settings.md) explains persistence and failure semantics.
After reconnection, check boot settings health under Product. An invalid record or read failure loads defaults;
an unchanged save will not repair it. For an invalid record, save an intended settings change on a save-capable
image, then reconnect and check that health reports saved settings. For a read failure, check the
[UART log](console.md#uart) and investigate before saving: defaults could overwrite an unread record.
Boot health describes the last boot, not a later save. Do not automatically retry an uncertain save.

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
