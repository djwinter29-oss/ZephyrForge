# Diagnostic shells

[Documentation](../README.md) / Guides / Diagnostic shells

ZephyrForge offers optional UART diagnostics and an authenticated SSH shell on Wi-Fi-capable images with a
dedicated SSH key partition. Both are disabled by default and are switched on in the dashboard's
**Configure Board** dialog (applied after reboot); images that do not save settings start every built shell.
USB HID remains mandatory dashboard management;
SSH does not replace USB HID or BLE authorization.

The plaintext TCP shell and its browser relays have been removed. Use an ordinary SSH client, not the dashboard,
for network diagnostics.

## UART

Enable `--with uart-shell`. Open the board's console at **115200 baud, 8N1**, without flow control or local echo.
Pico boards need a 3.3 V USB-UART adapter; see the [hardware guide](../hardware/README.md#raspberry-pi-pico-targets).
The prompt is `ZephyrForge> `. Logs share the UART and may interrupt it. Close the terminal before UART flashing.
The native USB interface is HID, plus optional MSC, not a CDC serial shell.

The dialog's serial-terminal switch gates the shell at boot; a brief prompt may precede the switch taking effect.
UART access is unauthenticated and requires trusted physical access.

## SSH

The initial supported SSH target is ESP32-S3. Native Zephyr SSH is Apache-2.0 licensed and remains an experimental
upstream subsystem. It uses public-key authentication only, with one client and one shell channel at a time.
There is no password login, file transfer, or browser SSH terminal.

### Prepare an authorized client key

Keep the private key on your computer. Export only the RSA public key in PEM format for the firmware build:

```sh
ssh-keygen -t rsa -b 3072 -f ~/.ssh/zephyrforge
ssh-keygen -e -m PKCS8 -f ~/.ssh/zephyrforge.pub > /tmp/zephyrforge-authorized.pem
bash tools/firmware/build.sh --board esp32s3 --with ssh-shell \
  --ssh-authorized-key /tmp/zephyrforge-authorized.pem
```

The build requires the explicit public-key file. Never pass a private key or use shared sample credentials.
The authorized public key is part of the image; changing authorized access requires building and flashing a new
image. Firmware built with the same public key authorizes that client on each device.
Retain the exported public key with the build inputs so that the image can be rebuilt.

### Connect

Provision Wi-Fi through USB HID and wait for an IPv4 address in the dashboard. Connect with:

```sh
ssh -i ~/.ssh/zephyrforge zephyrforge@BOARD_IP
```

The server listens on port **22**, including while a temporary Wi-Fi test is active. The Wi-Fi switch controls
connectivity, not whether SSH is compiled. UART and SSH may be enabled together.

Each device generates a unique 2048-bit RSA host key after its first IPv4 connection in an SSH-enabled image.
Initialization and key generation run outside the management loop. On ESP32-S3, SSH images disable Wi-Fi modem
sleep so the RF entropy source remains active; SSH waits for an IPv4 link before initializing cryptographic keys.
This increases wireless power consumption. Images without SSH retain the normal Wi-Fi power-saving policy.
The key persists across reboots and ordinary firmware uploads.
On the N16R8 target, SSH images place network buffers in PSRAM to leave internal heap space for cryptography.
The first SSH connection uses the client's normal trust-on-first-use host-key workflow: establish that trust on
a trusted connection. Keep host-key checking enabled, and investigate unexpected key changes rather than deleting
known-host entries automatically.

### Key storage and recovery

The ESP32-S3 reserves flash `0xFB1000` through `0xFB3FFF` for SSH keys, separate from the boot-settings sector.
NVS stores the private host key with data-integrity checks; it is **not encrypted at rest**. Protect physical
flash, UART-download and JTAG access. Keys never enter dashboard reports or application logs.

Only a completely erased SSH partition permits generation of a new identity. An unreadable, invalid or incomplete
key store leaves SSH unavailable and logs an error; USB HID remains available. Do not automatically erase or
regenerate keys to recover. A maintainer-approved erase of this partition, or a full-chip erase, resets the SSH
identity and requires deliberate client trust renewal. Clearing ordinary boot settings does not clear SSH keys.

## Commands and limits

Use `help` and `device list` for native diagnostics. Use the dashboard for settings, wireless and SD ownership.
The network shell excludes kernel thread/reboot controls, memory access, flash, filesystem, network configuration,
and Bluetooth commands. The kernel shell is available only in UART-only diagnostic builds.

Logs are not forwarded to the network shell, and command history is disabled. Authentication does not make
arbitrary downstream shell commands safe: review every additional command before exposing it over SSH.
