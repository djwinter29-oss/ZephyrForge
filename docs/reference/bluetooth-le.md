# Bluetooth LE

[Documentation](../README.md) / Reference / Bluetooth LE

The ESP32-S3 exposes public standard Bluetooth LE device information. USB HID is the only management link.
Bluetooth does not expose reports, commands, Wi-Fi credentials, or a ZephyrForge-specific GATT service.

## Discovery and services

When enabled for boot, the device advertises as `<name-prefix>-<serial>`, where the default prefix is
`ZephyrForge` and the serial is the 16 uppercase hexadecimal digits reported over USB. The complete name is in
the scan response. Advertising uses general discoverability and starts with a 60 ms interval; after 30 seconds it
changes to 500 ms. Advertising restarts after a connection is released. Runtime state is available through USB
Feature report 12.

| Service | Characteristics |
| --- | --- |
| Generic Access (`1800`) | Device Name (`2A00`); Appearance (`2A01`, unknown/zero) |
| Generic Attribute (`1801`) | Service Changed (`2A05`); Database Hash (`2B2A`) |
| Device Information (`180A`) | Manufacturer Name (`2A29`); Model Number (`2A24`); Firmware Revision (`2A26`) |

These standard characteristics are public. The standard Service Changed subscription descriptor is writable;
it does not authorize or provide management operations.

## Project identity

Project builds can set `CONFIG_ZF_BLE_DEVICE_NAME_PREFIX`, `CONFIG_ZF_BLE_MANUFACTURER_NAME`, and
`CONFIG_ZF_BLE_MODEL_NUMBER` in their Kconfig configuration. All default to `ZephyrForge`; the firmware revision
uses the build's `ZEPHYRFORGE_VERSION`. The board serial remains appended to the advertised name. The name prefix
must leave room for the hyphen and serial within both the configured Bluetooth device-name limit and the 31-byte
advertising-data limit; an oversized name fails the build.

## Security properties

The public service does not initiate pairing, require encryption, or authenticate clients. Anyone nearby can
observe the advertised name and read the public characteristics. Do not treat the name or serial as a secret or
an authenticated identity. Bluetooth can be disabled through the saved radio switch over USB.

Older settings records may contain a legacy Control key; it is retained for record and USB compatibility but is
not used by Bluetooth. See [boot settings](boot-settings.md#record-format). Future BLE management would require
LE Secure Connections encryption and appropriate command authorization; the current firmware offers none.
