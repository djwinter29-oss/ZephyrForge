# Documentation

**New board?** [Get a board running](guides/README.md) takes you from choosing an image to seeing live telemetry.

## Use a board

| Task | Guides |
| --- | --- |
| Install firmware | [Boards and connectors](hardware/README.md) · [Flash an image](guides/flashing.md) |
| Connect over USB | [Choose a dashboard](../host/README.md) · [Controls and recovery](../host/README.md#connect-over-usb) |
| Use storage | [Wire an SD card](hardware/sd-card-wiring.md) · [Mount, export and benchmark](guides/sd-card.md) |
| Set up radios | [Wi-Fi and Bluetooth](guides/wireless.md) |
| Run diagnostics | [UART and SSH shells](guides/diagnostic-shells.md) |

## Develop, validate and release

- **Build:** [Standard firmware](development/firmware-build.md) or [custom builds](development/manual-firmware-builds.md).
- **Develop:** [Architecture](development/architecture.md), [firmware tests](development/firmware-development.md),
  [hosts and dashboards](development/host-development.md).
- **Validate hardware:** [Manual checks](validation/manual-checks.md) and [recorded results](validation/README.md).
- **Release:** [Publication procedure](releases/README.md) and [reproducible builds](releases/reproducible-builds.md).

## Reference

[USB HID](reference/usb-hid.md), [Bluetooth LE](reference/bluetooth-le.md),
[Dashboard HTTP API](reference/http-api.md), [Boot settings](reference/boot-settings.md),
[SD storage](reference/sd-storage.md)

## Repository policies

[Security](../SECURITY.md) owns private reporting, deployment assumptions and credential exposure.
[Contributing](../CONTRIBUTING.md) owns contributor workflows and documentation conventions.

## Documentation ownership

Change the page that owns the fact. Edit another page only if its own instructions, contract or links would
otherwise be wrong. Update this map when responsibility moves, not when a value changes.

- **Navigation** points to tasks. Keep versions, defaults, board inventories and test outcomes out of indexes.
- **Guides** own actions and decisions. Keep commands runnable and safety checks beside the risky action.
- **References** own observable behavior and exact values at their interface. A physical pin assignment belongs
  to hardware; its byte encoding belongs to USB HID; its JSON representation belongs to the HTTP API.
- **Evidence** belongs in the dated record alone. Adding a run does not require editing a summary or checklist.

### Hardware

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Board hardware | [Boards and connections](hardware/README.md) | Board and radio support, connectors, UART and LED pins, memory and reserved pins |
| SD wiring | [SD-card wiring](hardware/sd-card-wiring.md) | SD pins, detection polarity, pull-ups and electrical constraints |

### Guides

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| First connection | [Getting started](guides/README.md) | One path from board selection to live telemetry |
| Firmware installation | [Flashing](guides/flashing.md) | Release-image selection and board-specific upload procedures |
| Card operation | [Use an SD card](guides/sd-card.md) | Card preparation, safe USB handoff and benchmark operation |
| Wireless operation | [Wireless setup](guides/wireless.md) | Wi-Fi provisioning and Bluetooth radio settings |
| Diagnostic access | [Diagnostics](guides/diagnostic-shells.md) | UART console, shell and SSH setup, access and recovery |

### Hosts and dashboards

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Common operation | [Host overview](../host/README.md) | Dashboard selection, USB access, shared controls and recovery steps |
| Browser client | [Direct](../host/direct/README.md) | WebHID setup, launch, wireless controls and tab-specific recovery |
| Python bridge | [Python](../host/python/README.md) | Installation, server launch and CLI |
| .NET bridge | [.NET](../host/dotnet/ZephyrForge/README.md) | Packaged and source launches, port and startup board selection |
| Bridge frontend | [Shared dashboard](../host/web/README.md) | Interactive board selection, status display, radio controls and reload behavior |

### Development

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Firmware design | [Architecture](development/architecture.md) | Service boundaries, startup and concurrency invariants |
| Zephyr patches | [Patch policy](../patches/zephyr/README.md) | Acceptance criteria and versioned inventory |
| Standard builds | [Firmware builds](development/firmware-build.md) | Wrapper identifiers, profiles, module defaults and output paths |
| Custom builds | [Manual firmware builds](development/manual-firmware-builds.md) | Manual workspace, board overlays and regulatory configuration |
| Firmware changes | [Firmware development](development/firmware-development.md) | Extension guidance and software test commands |
| Host changes | [Host development](development/host-development.md) | Host/dashboard boundaries, development and test commands |

### Reference

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| USB wire protocol | [USB HID](reference/usb-hid.md) | Discovery, report layouts, command results and client validation |
| Bluetooth interface | [Bluetooth LE](reference/bluetooth-le.md) | Advertising, public services and security properties |
| Bridge API | [Dashboard HTTP API](reference/http-api.md) | Python/.NET routes, JSON fields and errors |
| Persistent settings | [Boot settings](reference/boot-settings.md) | Defaults, record format, persistence API and flash safety |
| Storage behavior | [SD storage](reference/sd-storage.md) | Controllers, bus clocks, mount lifecycle, ownership and benchmark execution |

### Validation

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Evidence limits | [Validation](validation/README.md) | How to interpret coverage |
| Manual checks | [Manual hardware checks](validation/manual-checks.md) | Procedures, acceptance criteria, record naming and required fields |
| Observations | [Dated records](validation/records/) | One file per run: setup, observations, results and gaps |

### Releases

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Publication | [Release procedure](releases/README.md) | Release gates, packaging, distribution and publication |
| Build provenance | [Reproducible firmware builds](releases/reproducible-builds.md) | Receipt contents, input checks, limitations and cross-host comparison |
