# Security

Do not put credentials or exploitable details in public issues. Report vulnerabilities through
[GitHub private vulnerability reporting](https://github.com/djwinter29-oss/ZephyrForge/security/advisories/new).

## Security boundaries

ZephyrForge is a local development foundation, not a hardened product security design.

## Deployment requirements

The default supported envelope is a trusted local development environment: operators control the board, USB and
console access; there is one state-changing management client; bridge hosts remain on loopback. Nearby radio observers
and physical attackers are not promised confidentiality. Do not use this envelope for safety-critical control or
unattended deployments requiring authenticated firmware or guaranteed persistence.

Settings saves are infrequent maintenance operations. Loss of the old settings after interrupted programming,
followed by complete defaults and explicit recommissioning, is an accepted foundation limitation. Recovery and upgrades
use operator-supervised flashing, not automatic command replay or an OTA guarantee. Record-format changes require a
version change and explicit migration or default-reset behavior.

Before a production deployment, its owner must approve physical-access policy, radio/status confidentiality,
credential protection, required interrupted-save behavior, settings write rate/field lifetime, and firmware
update/recovery requirements. If these exceed the current contracts, implement and test appropriate native
platform mechanisms before qualifying that deployment. An engineering review score is not security approval.
The release owner also approves the qualification scope and resource and responsiveness budgets.

## Management links

USB HID is the only management link and uses physical access. The ESP32-S3 also exposes public standard
Bluetooth device information without pairing or encryption. See the
[Bluetooth security properties](docs/reference/bluetooth-le.md#security-properties).

Optional diagnostic shells are disabled by default. UART requires trusted physical access; network diagnostics
use SSH encryption and public-key authentication. The plaintext TCP shell and browser
relays are not supported. SSH host keys remain unencrypted in flash; protect physical access and retain client
host-key checking. See [diagnostic shells](docs/guides/diagnostic-shells.md) for provisioning, trust and recovery.

Python and .NET bridge hosts bind to loopback. Do not expose or reverse-proxy them to a network without a separate
authentication design. See the [host API](docs/reference/http-api.md#routes).

## Stored credentials

Wi-Fi credentials and any legacy Control key are stored unencrypted in flash. Physical flash, UART-download, or JTAG access
can recover them. Reports and pending-operation journals do not contain credentials. See
[settings and flash safety](docs/reference/boot-settings.md#record-format).

## Storage safety

Firmware mounts existing cards without formatting. Physical removal during writes and power loss can corrupt the
filesystem; safely eject before returning USB ownership. See [card handling and handoff](docs/guides/sd-card.md).
