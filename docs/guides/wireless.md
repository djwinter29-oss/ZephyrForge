# Wireless setup

[Documentation](../README.md) / Guides / Wireless

Check [which radios your board supports](../hardware/README.md). The dashboard only offers radios included
in the installed image. Before enabling Wi-Fi on a Pico W variant, verify the
[build's country setting](../development/manual-firmware-builds.md#raspberry-pi-pico-family) matches your regulatory region.

## Open radio settings

Connect over USB and open **Device information**. For the controls in your client, see
[Direct](../../host/direct/README.md#wireless-settings) or the
[shared Python/.NET dashboard](../../host/web/README.md#wireless-settings).

## Wi-Fi

Use a **2.4 GHz WPA2-Personal or open network with DHCP**. WPA3-SAE and enterprise networks are not supported.
With a saved SSID the board joins automatically at boot. Confirm connection by checking for an IPv4 address.
Pico W uses an experimental entropy source for its network random generator, even when SSH is disabled. This source
has not been security validated.

1. Select a scanned network or enter its name (SSID).
2. Enter a password if required, then choose **Test connection**.
3. Use **Save&Reboot** after a successful test to persist the credentials.

Testing does not write flash. Changing either field requires another successful test before the dashboard allows
saving. **Canceling a test reloads saved settings on the board and discards all unsaved board edits**, not just Wi-Fi.

Manual tests and scans are available on Wi-Fi-capable boards even without boot-time credentials.
Scanning pauses an in-progress saved-network join, which resumes afterward. A test needs an IPv4 address;
association alone is not enough. After canceling a join, wait for disconnection before starting another.
If the driver never completes a timed-out scan, reboot before scanning again. See
[wireless command rules](../reference/usb-hid.md#wireless-command-rules) for timeouts and retries.

## Bluetooth LE

On ESP32-S3, Bluetooth exposes public device information when a saved Bluetooth credential enables it at boot.
The credential does not authenticate these public services. The dashboards do not provide a BLE client;
management remains USB-only.
Copy a newly generated key before saving: saved keys cannot be read back. Disabling Bluetooth and saving
permanently clears its key. Credentials are stored unencrypted in flash.
See the [BLE specification](../reference/bluetooth-le.md) for the public services and the
[security boundaries](../../SECURITY.md#management-links) before connecting.

## Save settings

Safely eject and [return an exported SD card](sd-card.md#export-or-return-a-card) before saving.
Review **all** pending changes. Disabling Wi-Fi and saving clears its credentials; enabling it again requires
provisioning. Automatic retries pause until Wi-Fi edits are saved or discarded.

**Save&Reboot** schedules a reboot even if writing fails. After reconnecting, verify the settings rather than
assuming the reboot proves success. If settings could not be read, check the [UART log](diagnostic-shells.md#uart)
before saving: defaults could overwrite an unread record. See [save and reboot](../reference/boot-settings.md#save-and-reboot).
Never automatically retry an uncertain save.

## Troubleshooting and recovery

The driver reports a generic connection failure for both a wrong password and a missing access point. Check the
network band, SSID, password, DHCP service, and [UART log](diagnostic-shells.md#uart).

For a timed-out command or dropped connection, follow
[dashboard recovery](../../host/README.md#recover-after-a-timeout).

When compiled, the [SSH diagnostic shell](diagnostic-shells.md#ssh) is reachable on a usable IPv4 connection, including
a temporary test join.
