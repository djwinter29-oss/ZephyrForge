# Security boundaries

[Documentation](../README.md) / Reference / Security

ZephyrForge is a local development foundation, not a hardened product security design. This page summarizes the
security boundaries; each linked contract defines its operational details.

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
The release owner also approves the [qualification envelope and budgets](../validation/firmware-qualification.md).

## Management links

USB HID is the management link on every target and uses physical access. On the ESP32-S3, BLE additionally
authenticates commands with the Control key, and the link is encrypted with unauthenticated Just Works pairing.
That stops passive observers but not an active man-in-the-middle during pairing, who could read the saved SSID and
IP address. See the
[Bluetooth security properties](bluetooth-le.md#security-properties).

Optional diagnostic shells are disabled by default. UART requires trusted physical access; network diagnostics
use SSH encryption and public-key authentication, not the BLE Control key. The plaintext TCP shell and browser
relays are not supported. SSH host keys remain unencrypted in flash; protect physical access and retain client
host-key checking. See [diagnostic shells](../guides/console.md) for provisioning, trust and recovery.

Python and .NET bridge hosts bind to loopback. Do not expose or reverse-proxy them to a network without a separate
authentication design. See the [host API](http-api.md#routes).

## Stored credentials

Wi-Fi credentials and the Control key are stored unencrypted in flash. Physical flash, UART-download, or JTAG access
can recover them. Reports and pending-operation journals do not contain credentials. See
[settings and flash safety](boot-settings.md#record-format).

## Storage safety

Firmware mounts existing cards without formatting. Physical removal during writes and power loss can corrupt the
filesystem; safely eject before returning USB ownership. See [card handling and handoff](../guides/sd-card.md).
