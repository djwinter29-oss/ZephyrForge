# Diagnostics: UART console, shell and SSH

[Documentation](../README.md) / Guides / Diagnostic shells

UART console output and the UART shell are separate capabilities. Console logs are enabled in normal builds;
the interactive UART shell is opt-in. Wi-Fi builds enable SSH by default and require an authorized public key.
Use a serial terminal for [UART](#uart) or an SSH client for [Wi-Fi diagnostics](#ssh). Dashboard management uses USB HID.

## UART

Open the board's console at **115200 baud, 8N1**, without flow control or local echo. Normal console output is
available without enabling an interactive shell. Pico boards need a 3.3 V USB-UART adapter; see the
[hardware guide](../hardware/README.md#raspberry-pi-pico-targets).

To enter commands, build with `--with uart-shell`. The prompt is `ZephyrForge> `. Logs share the UART and may
interrupt an interactive prompt. Close the terminal before UART flashing. The native USB interface is HID, plus
optional MSC, not a CDC serial shell.

UART access is unauthenticated and requires trusted physical access.

## SSH

SSH is supported on ESP32-S3, available experimentally on Pico W, and build-tested on Pico 2 W.
The RP2040 random source used by Pico W has not been security validated; use its experimental image only on a
trusted network, not for production.
Native Zephyr SSH is Apache-2.0 licensed and remains an experimental upstream subsystem. It uses public-key
authentication only, with one client and one shell channel at a time. There is no password login, file transfer,
or browser SSH terminal.

### Prepare an authorized client key

One client key can authorize access to multiple boards. Keep the private key on your computer. If you already
have an RSA key, skip generation and substitute its path for `~/.ssh/zephyrforge` throughout.

```sh
ssh-keygen -t rsa -b 3072 -f ~/.ssh/zephyrforge
```

Export only the public key as PEM. Use a new output filename to avoid overwriting an existing file.
From the repository root:

```sh
ssh-keygen -e -m PKCS8 -f ~/.ssh/zephyrforge.pub > ~/.ssh/zephyrforge-authorized.pem
bash tools/firmware/build.sh --board esp32s3 \
  --ssh-authorized-key ~/.ssh/zephyrforge-authorized.pem
```

[Flash the build](flashing.md#esp32-s3).
The authorized public key is embedded in the image. Retain it for rebuilds; changing it requires rebuilding
and flashing. Never pass a private key or use shared sample credentials.

For an experimental Pico W image, use the same public key with:

```sh
bash tools/firmware/build.sh --board pico_w --storage none \
  --ssh-authorized-key ~/.ssh/zephyrforge-authorized.pem
```

This example has no SD-card support; omit `--storage none` to build with SDMMC. Pico W SSH with SD storage is
build-tested but has not been physically validated. It uses a 20 KiB libc heap and dynamically allocated PSA key
material. Its shared Wi-Fi packet pool is reduced from 20 to 16 buffers to leave more RAM available, potentially
reducing capacity during bursts. Concurrent workload memory needs have not been measured. Check the
[Pico W country setting](../development/manual-firmware-builds.md#raspberry-pi-pico-family) before use, then
[flash the UF2](flashing.md#raspberry-pi-pico).

### Connect

[Set up Wi-Fi](wireless.md#wi-fi) through USB HID. Replace `BOARD_IP` with the IPv4 address shown in the
dashboard. On first use, establish trust on a trusted network. Keep host-key checking enabled and investigate
unexpected key changes rather than deleting saved entries.

```sh
ssh -i ~/.ssh/zephyrforge zephyrforge@BOARD_IP
```

The server listens on port **22**, including during a temporary Wi-Fi test. Enabling Wi-Fi cannot add SSH to
an image built without it. UART and SSH may be enabled together. At `ZephyrForge>`, try `help`. To disconnect
in OpenSSH, press Enter, then type `~.`.

SSH may not be ready immediately. After the first IPv4 connection, each device generates a unique 2048-bit RSA
host key outside the management loop. Pico W provisioning may take several minutes; keep the board powered until
it finishes. The key persists across reboots and ordinary firmware uploads.
ESP32-S3 SSH images disable Wi-Fi modem sleep to keep the RF entropy source active, increasing power consumption.
On N16R8 they use PSRAM for network buffers to leave internal heap space for cryptography.

### Key storage and recovery

The ESP32-S3 reserves flash `0xFB1000` through `0xFB3FFF` for SSH keys, separate from the boot-settings sector.
All Pico-family images reserve an SSH key partition after the boot-settings sector; SSH builds use it for the host key.
See the [flash layout](../reference/boot-settings.md#flash-reservation).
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
