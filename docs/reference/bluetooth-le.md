# Bluetooth LE

[Documentation](../README.md) / Reference / Bluetooth LE

The ESP32-S3 exposes public standard Bluetooth LE device information. USB HID is the only management link.
Bluetooth does not expose reports, commands, Wi-Fi credentials, or a ZephyrForge-specific GATT service.

## Discovery and services

When enabled for boot, the ESP32-S3 advertises as `ZF-<five digits>` by default. The digits are characters 8-12 of
the 16-digit uppercase USB serial: the last five hexadecimal digits of the base MAC, before four padding zeros.
For example, serial `50787D173E8C0000` produces `ZF-73E8C`. Short names can collide between boards; use the full USB
serial to distinguish them. The complete name is in the scan response. Advertising uses general discoverability and
starts with a 60 ms interval; after 30 seconds it changes to 500 ms. Advertising restarts after a connection is
released. Runtime state is available through USB Feature report 12.

| Service | Characteristics |
| --- | --- |
| Generic Access (`1800`) | Device Name (`2A00`); Appearance (`2A01`, unknown/zero) |
| Generic Attribute (`1801`) | Service Changed (`2A05`); Database Hash (`2B2A`) |
| Device Information (`180A`) | Manufacturer Name (`2A29`); Model Number (`2A24`); Firmware Revision (`2A26`) |

These standard characteristics are public. The standard Service Changed subscription descriptor is writable;
it does not authorize or provide management operations.

## Project identity

Project builds can set `CONFIG_ZF_BLE_DEVICE_NAME_PREFIX`, `CONFIG_ZF_BLE_MANUFACTURER_NAME`, and
`CONFIG_ZF_BLE_MODEL_NUMBER` in their Kconfig configuration. The prefix defaults to `ZF`; manufacturer and model
default to `ZephyrForge`. The firmware revision uses the build's `ZEPHYRFORGE_VERSION`. The name prefix must leave
room for the hyphen and five serial characters within both the configured Bluetooth device-name limit and the
31-byte advertising-data limit; an oversized name fails the build.

## Security properties

The [saved credential](boot-settings.md#record-format) enables Bluetooth at boot. Clear it over USB to disable
Bluetooth. It does not authenticate clients. The public service neither initiates pairing nor requires encryption.
Anyone nearby can observe the name and read public characteristics. Neither the name nor the serial is secret or
proof of identity.

Future BLE management must require LE Secure Connections encryption and Control-key authorization; the current
firmware offers neither.
