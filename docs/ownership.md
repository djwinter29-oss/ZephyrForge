# Documentation ownership

[Documentation](README.md) / Ownership

Each topic has one authoritative home below. Guides explain how to perform a task; references define its exact
contract. Overviews may summarize a topic, but should link to its owner instead of repeating its details. Historical
records describe only the setup and results recorded at the time.

## Use a board

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| First connection | [Getting started](getting-started.md) | One path from board selection to live telemetry |
| Board hardware | [Boards and connections](hardware/README.md) | Supported boards, connectors, memory and reserved pins |
| SD wiring | [SD-card wiring](hardware/sd-card-wiring.md) | Pin maps and electrical requirements |
| Firmware installation | [Flashing](guides/flashing.md) | Release-image selection and board-specific upload procedures |
| Dashboard selection | [Choose a dashboard](guides/dashboards/README.md) | Comparison and links to Direct, Python and .NET launch guides |
| Dashboard operation | [Use a dashboard](guides/dashboard-use.md) | USB connection, common controls and uncertain-command recovery |
| Card operation | [Use an SD card](guides/sd-card.md) | Card preparation, safe USB handoff and benchmark operation |
| Wireless operation | [Wireless setup](guides/wireless.md) | Wi-Fi provisioning and Bluetooth radio settings |
| Diagnostic shells | [Diagnostic shells](guides/console.md) | UART and SSH setup, access and key recovery |

## Develop and release

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Firmware design | [Architecture](development/architecture.md) | Service boundaries, startup and concurrency invariants |
| Standard builds | [Firmware builds](development/firmware-build.md) | Wrapper, image selection and optional modules |
| Custom builds | [Manual firmware builds](development/manual-builds.md) | Manual workspace, board overlays and regulatory configuration |
| Build provenance | [Reproducible firmware builds](development/reproducible-builds.md) | Release input checks, limitations and cross-host comparison |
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
| Storage behavior | [SD storage](reference/sd-storage.md) | Driver configuration, mount lifecycle, ownership and benchmark execution |
| Security | [Security boundaries](reference/security.md) | Deployment assumptions, management links and credential exposure |

## Validation

| Topic | Authoritative document | Owns |
| --- | --- | --- |
| Evidence and gaps | [Validation](validation/README.md) | Coverage overview and index of dated records |
| Manual checks | [Manual firmware checks](validation/firmware-qualification.md) | SD card, visual dashboard and SSH checks and how to record them |

For contributing and documentation conventions, see [Contributing](../CONTRIBUTING.md).
