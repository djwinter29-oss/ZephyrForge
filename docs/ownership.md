# Documentation ownership

[Documentation](README.md) / Ownership

Change the page that owns the fact. Edit another page only if its own instructions, contract or links would
otherwise be wrong. Update this map when responsibility moves, not when a value changes.

- **Navigation** points to tasks. Keep versions, defaults, board inventories and test outcomes out of indexes.
- **Guides** own actions and decisions. Keep commands runnable and safety checks beside the risky action.
- **References** own observable behavior and exact values at their interface. A physical pin assignment belongs
  to hardware; its byte encoding belongs to USB HID; its JSON representation belongs to the HTTP API.
- **Evidence** belongs in the dated record alone. Adding a run does not require editing a summary or checklist.

## Use a board

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| First connection | [Getting started](getting-started.md) | One path from board selection to live telemetry |
| Board hardware | [Boards and connections](hardware/README.md) | Board and radio support, connectors, UART and LED pins, memory and reserved pins |
| SD wiring | [SD-card wiring](hardware/sd-card-wiring.md) | SD pins, detection polarity, pull-ups and electrical constraints |
| Firmware installation | [Flashing](guides/flashing.md) | Release-image selection and board-specific upload procedures |
| Dashboard selection | [Choose a dashboard](guides/dashboards/README.md) | Browser versus local bridge |
| Dashboard launch | [Direct](guides/dashboards/direct.md), [Python](guides/dashboards/python.md), [.NET](guides/dashboards/dotnet.md) | Each client owns its prerequisites, installation, launch options and default URL |
| Dashboard operation | [Use a dashboard](guides/dashboard-use.md) | USB connection, common controls and uncertain-command recovery |
| Card operation | [Use an SD card](guides/sd-card.md) | Card preparation, safe USB handoff and benchmark operation |
| Wireless operation | [Wireless setup](guides/wireless.md) | Wi-Fi provisioning and Bluetooth radio settings |
| Diagnostic shells | [Diagnostic shells](guides/console.md) | UART and SSH setup, access and key recovery |

## Develop and release

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Firmware design | [Architecture](development/architecture.md) | Service boundaries, startup and concurrency invariants |
| Standard builds | [Firmware builds](development/firmware-build.md) | Wrapper identifiers, profiles, module defaults and output paths |
| Custom builds | [Manual firmware builds](development/manual-builds.md) | Manual workspace, board overlays and regulatory configuration |
| Build provenance | [Reproducible firmware builds](development/reproducible-builds.md) | Receipt contents, input checks, limitations and cross-host comparison |
| Firmware changes | [Firmware development](development/firmware.md) | Extension guidance and software test commands |
| Host changes | [Host development](development/host-tools.md) | Host/dashboard boundaries, development and test commands |
| Publication | [Release procedure](development/releases.md) | Release gates, packaging, distribution and publication |

## Contracts

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| USB wire protocol | [USB HID](reference/usb-hid.md) | Discovery, report layouts, command results and client validation |
| Bluetooth interface | [Bluetooth LE](reference/bluetooth-le.md) | Advertising, public services and security properties |
| Bridge API | [Dashboard HTTP API](reference/http-api.md) | Python/.NET routes, JSON fields and errors |
| Persistent settings | [Boot settings](reference/boot-settings.md) | Defaults, record format, persistence API and flash safety |
| Storage behavior | [SD storage](reference/sd-storage.md) | Controllers, bus clocks, mount lifecycle, ownership and benchmark execution |
| Security | [Security boundaries](reference/security.md) | Deployment assumptions, management links and credential exposure |

## Validation

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Evidence limits | [Validation](validation/README.md) | How to interpret coverage |
| Manual checks | [Manual firmware checks](validation/firmware-qualification.md) | Procedures, acceptance criteria, record naming and required fields |
| Observations | [Dated records](validation/records/) | One file per run: setup, observations, results and gaps |

For contributing and documentation conventions, see [Contributing](../CONTRIBUTING.md).
