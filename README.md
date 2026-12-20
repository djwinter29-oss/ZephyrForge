# ZephyrForge

[![PR Check](https://github.com/djwinter29-oss/ZephyrForge/actions/workflows/pr-check.yml/badge.svg?branch=main)](https://github.com/djwinter29-oss/ZephyrForge/actions/workflows/pr-check.yml)
[![Release](https://github.com/djwinter29-oss/ZephyrForge/actions/workflows/release.yml/badge.svg)](https://github.com/djwinter29-oss/ZephyrForge/actions/workflows/release.yml)
[![License: BSD 3-Clause](https://img.shields.io/badge/License-BSD%203--Clause-blue.svg)](LICENSE)

**Quick links:** [Releases](https://github.com/djwinter29-oss/ZephyrForge/releases) · [Hardware setup](docs/hardware/README.md) · [Direct Dashboard](https://djwinter29-oss.github.io/ZephyrForge/) · [PyPI package](https://pypi.org/project/zephyrforge/)

ZephyrForge is a starting point for MCU applications built on Zephyr. It handles board diagnostics, boot settings,
wireless setup, and optional SD storage. You add your application's peripherals and processing.

The dashboards connect over USB HID; the ESP32-S3 also offers public Bluetooth LE device information. UART carries console
logs and a diagnostic shell, not dashboard management; Espressif boards also use it for flashing, while Pico boards
flash UF2 over USB. STM32 boards use SWD for source-build flashing.

The primary target is ESP32-S3-DevKitC-1 N16R8; Raspberry Pi Pico, Blackpill F411CE and
NUCLEO-H753ZI variants are also available.
Check [boards and connections](docs/hardware/README.md) for exact models, memory requirements, and supported links.

## Start here

| What you want to do | Start with |
| --- | --- |
| Set up a new board | [Get a board running](docs/getting-started.md) |
| Connect to installed firmware | [Choose a dashboard](docs/guides/dashboards/README.md) |
| Read status, change settings, or recover a command | [Use a dashboard](docs/guides/dashboard-use.md) |
| Build firmware or select optional modules | [Firmware builds](docs/development/firmware-build.md) |
| Find a guide, contract, test record, or its owner | [Documentation and ownership](docs/README.md) |

## Build your application

Fork the repository and pin the revision you validate. Start with the [architecture](docs/development/architecture.md)
for service boundaries and concurrency, then [firmware development](docs/development/firmware.md) for extension
points and tests. ZephyrForge uses one application core.

ZephyrForge shares [PicoForge](https://github.com/djwinter29-oss/PicoForge)'s purpose, but uses Zephyr rather than the
Pico SDK. It is not a compatible firmware port.

## Zephyr patches

The pinned Zephyr 4.5.0 checkout uses four [maintained patches](patches/zephyr/v4.5.0/).
These follow the [downstream patch policy](patches/zephyr/README.md): keep only fixes needed for safe or correct
application operation and remove them when the upstream fix is available.

| Patch | Purpose |
| --- | --- |
| [SD stack](patches/zephyr/v4.5.0/0001-sd-retain-cid.patch) | Retain the card's raw CID and prevent uncertain SD write replay. |
| [ESP32 pin drive](patches/zephyr/v4.5.0/0002-pinctrl-esp32-drive-strength.patch) | Allow pin configuration to specify output drive strength. |
| [STM32 SDMMC](patches/zephyr/v4.5.0/0003-stm32-sdmmc-cid-and-bounded-waits.patch) | Expose CID and bound transfer and card-ready waits. |
| [Wi-Fi scans](patches/zephyr/v4.5.0/0004-wifi-scan-failure-and-ssid.patch) | Preserve AIROC SSID bytes and report AIROC aborts and ESP32 scan retrieval errors. |

The build wrapper applies them automatically; [manual builds](docs/development/manual-builds.md#manual-workspace-setup)
must apply them explicitly.

## Safety and validation

Review the [security boundaries](docs/reference/security.md) before connecting networks and the
[SD-card guide](docs/guides/sd-card.md) before using a card with data.
[Validation and qualification](docs/validation/README.md) separates recorded hardware evidence
from software checks and open gaps.

## Contributing

For changes and publication, see [Contributing](CONTRIBUTING.md) and the [release procedure](docs/development/releases.md).

## License

[BSD 3-Clause](LICENSE). Third-party dependencies and radio blobs retain their own licenses.
