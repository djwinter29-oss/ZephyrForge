# Boot settings

[Documentation](../README.md) / Reference / Boot settings

For an application change, read [RAM copy lifecycle](#ram-copy-lifecycle) and [Using the API](#using-the-api).
For tooling or image compatibility, use [record format](#record-format) and [flash reservation](#flash-reservation).

## Scope and conventions

The device keeps a small set of **next-boot settings** in one flash record: the CPU clock profile, the Wi-Fi and BLE
switches, and the private wireless credentials. A successful save stores one verified record for the next boot.
Clock and radio switches apply at boot; Wi-Fi reads cached credentials together for each automatic connection attempt.
Each non-busy save attempts a flash write, even when the RAM copy matches the record. The wire encoding is HID
Feature report `2` and Feature report `20` opcode `5` in the [USB HID specification](usb-hid.md).
For provisioning steps, use the [wireless guide](../guides/wireless.md).

All record offsets and sizes are in bytes. Multibyte integers are little-endian.
SSID and Control-key fields are raw bytes; the passphrase is a NUL-terminated byte string.
The persistent record version is independent of HID/BLE payload versions and firmware semantic version.

Capitalized requirement words follow the [protocol convention](usb-hid.md#scope-and-conventions).

| Setting | Values | Default | Applied when |
| --- | --- | --- | --- |
| CPU clock (`zf_sysclk_profile_t`) | Default (240 MHz), 80, 160 or 240 MHz on S3 | Default | Early boot, before storage and radios |
| Wi-Fi / Bluetooth switches | Enabled or disabled | Enabled | Radio initialization at boot |
| Wi-Fi SSID and passphrase | See [record format](#record-format) | None | Each automatic connection attempt |
| Legacy Control key | 32 raw bytes, see [record format](#record-format) | None | Retained for compatibility; not used by Bluetooth |

An erased, missing or invalid record uses these defaults.

The selectable clock values apply to the ESP32-S3.
Raspberry Pi Pico images save the same record format and keep the devicetree build clock. W variants apply the
saved Wi-Fi switch and credentials, masking out BLE; non-W variants start no radios. W candidate credentials
remain RAM-only until committed.

STM32 images also save settings. Blackpill and NUCLEO accept only clock profile `0`, retain their 96 MHz and
480 MHz build clocks respectively, and mask out both radio switches. Settings saving has not been qualified on
Pico or STM32 hardware.

## RAM copy lifecycle

The settings service keeps one mutable RAM copy and a small boot snapshot of the clock and radio policy that this
firmware applied. Setters update the mutable copy directly. `zf_settings_discard()` reloads it from flash;
`zf_settings_save()` writes it. The boot snapshot remains unchanged until the next boot. It is policy, not proof that
clock or radio initialization succeeded.

```mermaid
stateDiagram-v2
    [*] --> Defaults: static zero initialization
    Defaults --> Loaded: boot reads and validates flash
    Loaded --> Changed: setter accepts a value
    Changed --> Changed: further setters
    Changed --> Loaded: discard reloads flash
    Changed --> Saved: save writes and verifies flash
    Changed --> Defaults: accepted save fails
```

A setter that rejects an out-of-range value returns `false` without changing the copy.

### Save and reboot

Each writer MUST validate every requested value before changing the RAM copy. The management save operation writes
the current copy and attempts to schedule a reboot whether the save succeeds or fails. A failed accepted save resets
the current RAM copy to defaults, including when work submission fails before flash I/O starts. The single flash
record may nevertheless still be valid (for example, if the write failed before erasing it), so boot validates the
record and loads it if valid; otherwise boot loads complete defaults.
If independently invoked settings flash I/O is already active, the reset is rejected and logged rather than changing
the cache during that operation.

- **Opcode `5`:** sets the clock and radio switches and, when the commit flag is set, applies the wireless values
  staged by opcodes `6`-`8` (SSID, passphrase and Control key).
- A failed save reported with detail `32` means reboot was scheduled; the host MUST NOT replay the save.
- Failed/detail `31` means flash save succeeded but reboot scheduling failed.
- Opcodes `6`-`8` hold separate wireless candidates, not settings-service state, until opcode `5`
  commits them. Opcode `9` tests staged credentials without saving them.

A failed flash write does not prove that flash is unchanged: an erase can complete before programming fails.
The RAM copy becomes defaults, while the next boot decides what to load by validating flash. If both saving and
reboot scheduling fail, opcode `5` reports Failed without a reboot-pending detail. Hosts MUST reconcile device state
and MUST NOT replay an uncertain or failed save automatically.

Settings reports read the RAM cache, not flash. During a save they can show the pending values; after a failed save
they show defaults, even if a valid older record remains on flash. A report alone does not confirm persistence.

## Boot sequence

Boot reads and validates the record before any settings consumer starts. Later consumers use the same RAM copies;
the [architecture reference](../development/architecture.md#lifecycle-and-failure-handling) defines startup order.

`zf_settings_load()` reads 148 bytes from the partition start. Read failure loads defaults with source
`READ_ERROR`; an erased record loads defaults with source `DEFAULTS`, a non-erased invalid record loads defaults
with source `INVALID`, and a valid record uses source `SAVED`. Defaults include no credentials.
USB Feature `14` reports the boot-time source; a later successful save does not change that boot observation.

A record is valid only if all of these hold: magic `EFCF`, version `1`, size `148`, matching CRC-32, clock profile
`0`–`3`, a zero byte 9, no unknown service bits, legacy byte 11 at most `3`, SSID length at most 32 with zero padding,
an empty or 8–63 byte NUL-terminated passphrase with zero padding, zero reserved bits, and a zero key whenever the
key-present flag is clear. Fields MUST NOT be applied partially. Loading MUST NOT write flash. An erased partition
(`0xFF`) loads defaults. `zf_settings_boot_source()` reports which case occurred at boot.

## Saving

`zf_settings_save()` is the only runtime firmware settings writer.
For each save, settings encodes the fields and CRC into a temporary buffer, erases the first settings sector
(4 KiB on ESP32/Pico, 128 KiB on these STM32 targets),
writes the 148-byte record in a zero-padded 256-byte buffer, and verifies it in 32-byte readback chunks. The write
fails before erase if the page does not fit the partition or the driver's write alignment does not divide 256 bytes.
The build rejects a settings partition that overlaps any read-only partition on the same flash device. A failed
write resets the current RAM copy to defaults.

The Zephyr ESP32 flash driver suspends the cache and serializes SPI-flash access while erasing and programming, so
other threads and radio interrupts may be delayed. Management runs the synchronous settings save on a dedicated
work queue. The record is encoded under the application mutex; erase, write and verification run without it.
USB holds the completed save result until it is read; new USB SET requests are rejected at the transfer level while
the save is pending or that result is unread. Every save may initially report Pending. The encoded record
and verification scratch buffer are cleared after use.

Flash operations that reach erase/program emit an informational duration entry. It spans erase, programming and
verification; it excludes lock acquisition, flash-area opening and transport response delivery. This is observability,
not a response-time guarantee; measure complete host response and concurrent read delay using the
[qualification procedure](../validation/firmware-qualification.md).

Every non-busy save attempts flash I/O, including when the RAM settings match the record or contain defaults. This
can repair an erased or invalid record. Success requires a successful erase, write, readback and byte-for-byte match
of the padded buffer.

## Record format

Little-endian, 148 bytes at the start of the settings sector.
Encoders MUST produce the fixed layout below; decoders MUST reject an unsupported version, invalid field,
incorrect size or CRC mismatch and load complete defaults.

| Offset | Size | Content |
| --- | --- | --- |
| 0 | 4 | magic `EFCF` |
| 4 | 2 | format version (`1`) |
| 6 | 2 | record size (`148`) |
| 8 | 1 | CPU clock profile (`0` Default, `1` 80 MHz, `2` 160 MHz, `3` 240 MHz) |
| 9 | 1 | Reserved, zero; no saved SD-card speed profile |
| 10 | 1 | Disabled services: bit 0 Wi-Fi, bit 1 Bluetooth; other bits invalid |
| 11 | 1 | Reserved legacy authentication byte; new records write zero, old values `0`–`3` are ignored |
| 12 | 1 | Wi-Fi SSID length (`0`–`32`) |
| 13 | 32 | Raw Wi-Fi SSID bytes; unused bytes zero |
| 45 | 64 | Wi-Fi passphrase, NUL-terminated; empty or 8–63 bytes; unused bytes zero |
| 109 | 32 | Legacy raw Control key; presence is recorded separately |
| 141 | 1 | Credential flags: bit 0 legacy key present; other bits zero |
| 142 | 2 | Reserved, zero |
| 144 | 4 | CRC-32 (IEEE, reflected) of bytes 0–143 |

The record stores profile IDs, not MHz; host protocols carry MHz. Service bits are stored as *disabled* flags:
zero enables both radios. An erased flash record is invalid; `0xFF` is not itself a valid switch field. Bit 2 and
other unknown service bits are invalid; the
[SSH diagnostic shell](../guides/console.md) has no saved switch.
The storage API accepts an empty passphrase or 8-63 non-NUL bytes and requires zero padding.
USB staging is stricter: its specification requires printable ASCII.
Any 32-byte legacy key value is representable, including all zero; clearing it removes the presence flag and zeros
the bytes. Existing records remain readable without migration or boot-time writes. Normal saves retain the key
unless explicitly cleared through the legacy USB interface.

Earlier records used byte 11 for an authentication mode. The station currently supports open networks and WPA2-PSK
only, so the byte is now reserved and ignored. Decoding still accepts legacy values `0`–`3`; subsequent saves write
zero there without changing the record version.

CRC-32 uses the reflected IEEE polynomial `0xEDB88320`, initial value `0xFFFFFFFF` and final XOR `0xFFFFFFFF`.
It covers bytes 0-143; the result occupies bytes 144-147 in little-endian order.
The check value for ASCII `123456789` is `0xCBF43926`. CRC detects corruption, not malicious modification or
credential authenticity.

Flash is **unencrypted**. Physical, UART-download or JTAG access can recover credentials, and erasing settings
clears them. ESP32-S3 flash encryption is not enabled by this starter.

**Power loss.** There is a single copy. Interrupted erase/program can destroy the old record; preservation of old
values is not guaranteed. At next boot, the device loads a complete valid record if one remains, otherwise complete
defaults with no credentials. Under defaults, both radio switches are enabled and Wi-Fi has no saved network.

One sector and no wear leveling are used because saves are infrequent user actions. If old
values must survive a power loss, or writes become frequent, upgrade to a dual-sector journal or Zephyr ZMS/NVS.
An incompatible record-format change MUST increment the record version and explicitly define migration or
default-reset behavior; it MUST NOT silently reinterpret a previous record.

## Flash reservation

The record lives at offset `0` of the devicetree `storage_partition`. On the `esp32s3_devkitc/esp32s3/procpu`
target, the N16R8 partition layout reserves one 4 KiB sector at `0xFB0000`.
The separate SSH key partition is described in the [diagnostic shell guide](../guides/console.md#key-storage-and-recovery).
The offset comes from board configuration, not a fixed application address.

- The build uses ESP simple boot, so the image is flashed at `CONFIG_FLASH_LOAD_OFFSET` (`0x0`).
  Build validation rejects a firmware image that would reach `storage_partition`.
- The standard flashing procedure avoids a full-chip erase, so normal uploads keep saved settings. A full-chip
  erase, or a different partition table, clears them.
A board or partition table without `storage_partition` does not build.

On the Raspberry Pi Pico boards, `storage_partition` starts at `0x100000`, directly after the 1 MiB code partition,
and fills the rest of the flash. Settings saves rewrite only its first 4 KiB sector. UF2 flashing writes only the
image's blocks.

STM32 images boot directly from internal flash at `0x08000000`, without MCUboot.
Blackpill reserves flash-relative `0x60000`-`0x7FFFF` for settings and limits code to 384 KiB.
NUCLEO reserves `0x1E0000`-`0x1FFFFF` and limits code to 1920 KiB. Each reserved region is one 128 KiB erase sector;
the record occupies its first 148 bytes. A settings save erases that full sector, not an assumed 4 KiB page.
Program only image sectors and avoid mass erase to retain settings.

To clear ESP32-S3 settings, erase only the first settings sector from an initialized workspace:

```sh
python -m esptool --chip esp32s3 --port PORT erase-region 0xFB0000 0x1000
```

This removes all saved settings, including wireless credentials. Do not erase the full chip.

## System clock

The saved profile is applied during early boot, after the settings load and before the radios, SD mount and
USB start. It never writes flash.

Default (`0` MHz), or a request equal to the build clock, keeps the build clock: 240 MHz on S3.
Other accepted profiles are applied through the platform clock driver.

- Kernel ticks come from the ESP32-S3 SYSTIMER (16 MHz from the 40 MHz crystal), not the CPU clock, so Zephyr
  timeouts and uptime are preserved.
- Wi-Fi and BLE start after the change; Espressif requires at least 80 MHz for the radios, and every profile meets
  that.
- An apply error is logged to the UART console and boot continues without reverting the saved profile.
  The boot snapshot does not certify that the requested clock was applied. Report `3` is the clock status path;
  hosts reject a zero clock instead of treating it as a measurement or substituting the requested value.

`cpu0 clock-frequency` in devicetree describes the **build** clock, not the runtime speed. Select another clock
through the saved profile on ESP32. Pico and STM32 expose only the build-default profile.

**Clock safety.** The supported profiles are within the ESP32-S3 frequency limits. Lower clocks reduce
throughput and can increase radio latency.

## Using the API

The settings API provides explicit boot load, direct RAM updates, save, reload-on-discard and next-boot snapshot
operations.
Call `zf_settings_load()` once during boot before settings consumers start.
Later callers MUST acquire the application lock for mutable-cache getters and setters and check each setter's boolean
result, including `zf_settings_reset_defaults()`. Boot getters may be read without the lock after initialization.
Call save and discard without holding the lock, in a thread where blocking is permitted. Both serialize cache access
and release the lock for flash I/O. Discard replaces the RAM copy with the validated record, or defaults if the
record cannot be read or validated, and returns an error for those failures or a concurrent save. Flash records are
validated on every load, including discard, so invalid data is never applied to the live cache. A failed flash write
leaves defaults in RAM.
The low-level save API does not schedule reboot; the control dispatcher schedules reboot after every accepted save
attempt, whether writing succeeds or fails. A save that succeeds but cannot schedule reboot reports Failed/detail `31`;
a failed save that does schedule reboot reports Failed/detail `32`.

The header exposes opaque SSID bytes, passphrase, radio-switch and Control-key accessors. Unprefixed getters return
the current RAM copy, `boot_` getters return the policy loaded for this boot. The inline `zf_sysclk_profile_mhz()` (`0`
for Default) and `zf_sysclk_profile_from_mhz()` convert between profile IDs and wire MHz.
The MHz-to-profile conversion returns an out-of-range profile for unknown MHz; callers MUST reject it rather
than convert it back into a default setting.

## Specification history

The initial record design was adapted from the
[PicoForge boot-settings design](https://github.com/djwinter29-oss/PicoForge/blob/5e615725b22714963c2d16ed56215042e1411553/docs/reference/settings.md)
at commit `5e615725b227`. This document defines the current contract.
