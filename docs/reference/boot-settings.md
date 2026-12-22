# Boot settings

[Documentation](../README.md) / Reference / Boot settings

Settings use one mutable RAM cache and one flash record: edit the cache, reload to discard, and save to persist.

- [Lifecycle](#ram-copy-lifecycle): boot, edits, discard, save and reboot.
- [API usage](#using-the-api): ownership, copied data, locking and errors.
- [Persistence](#saving): flash writes, verification and power-loss limits.
- [Record format](#record-format) and [flash reservation](#flash-reservation): compatibility and board safety.

## Scope and conventions

| Setting | Values | Default | Applied when |
| --- | --- | --- | --- |
| Wi-Fi SSID and passphrase | See [record format](#record-format) | None | Boot policy and each automatic connection attempt |
| Bluetooth credential | 0–63 opaque bytes | None | Bluetooth initialization at boot |

SSID presence enables automatic Wi-Fi joining; Bluetooth credential presence enables Bluetooth at boot.
These are configuration decisions, not proof that radio initialization succeeded.

All targets use the same record format. Raspberry Pi Pico W variants apply Wi-Fi credentials, masking out BLE;
non-W variants start no radios. STM32 images also save settings but start no radios. Settings saving has not been
qualified on Pico or STM32 hardware.

For provisioning, use the [wireless guide](../guides/wireless.md). The [USB HID specification](usb-hid.md) owns
configuration Report `2`, wireless Report `12` and control Report `20`; this page defines persistence, not a separate
wire protocol. Capitalized requirement words follow its [protocol convention](usb-hid.md#scope-and-conventions).

## RAM copy lifecycle

| Operation | RAM cache | Flash |
| --- | --- | --- |
| Boot or reload | Complete validated record, or complete defaults if erased, invalid or unreadable | Read only |
| Accepted edit | Supplied values | Unchanged |
| Rejected edit or busy load/save admission | Unchanged | Unchanged by the rejected operation |
| Successful save | Current values retained | Written and verified |
| Failed admitted save | Complete defaults | May retain an older record, contain the new record, or be invalid |

Settings reports describe this cache, not flash. Pending values or defaults in a report do not confirm persistence.
Settings-dependent reads are unavailable while another thread owns the settings mutex; they never wait for flash.

### Boot sequence

Call `zf_settings_load()` before settings consumers start; see the
[startup order](../development/architecture.md#lifecycle-and-failure-handling). Loading reads the record at the
partition start and validates it as a whole. Fields MUST NOT be applied partially, and loading MUST NOT write flash.
Invalid records and read failures return an error and are logged at boot.

Previous development records are incompatible; upgrading loads defaults and requires reconfiguring credentials.

### Editing, testing and discarding

Management opcodes `6`–`8` edit cached credentials. Opcode `9` tests its Wi-Fi credentials without saving.
Opcode `10` cancels the test and reloads flash, discarding **all** unsaved settings, not just Wi-Fi edits.
The Wi-Fi owner handles partial management edits: a changed SSID clears its previous password, while an unchanged
SSID retains it. Settings itself accepts only complete Wi-Fi pairs.

If reload fails, defaults replace the cache and obsolete edit metadata is cleared, but the operation reports Failed.
If work submission or admission fails before reload, cached edits remain.

Automatic Wi-Fi joins read a consistent credential copy. Wi-Fi owns retry eligibility: SSID changes and accepted
password edits block automatic joins, including writing the same password. Management notifies Wi-Fi after settings
save/reload completes. Successful save/reload permits retries; an admitted failure blocks them, while work-submission
failure or rejected admission leaves eligibility unchanged.
Settings itself stores no retry-policy state. Explicit credential tests remain permitted while automatic retries
are blocked.

### Save and reboot

Management opcode `5` attempts a reboot after every accepted save attempt, whether saving succeeds or fails.
Settings handles failure within its save operation. Defaults reset is private to settings; management cannot reset
the cache directly. If work submission or settings admission fails before saving starts, cached credentials and
edit/test metadata remain unchanged. The operation reports failure, and management still attempts reboot.

| Management result | Meaning |
| --- | --- |
| Completed | Flash save verified and reboot scheduled |
| Failed, detail `31` | Flash save verified, but reboot scheduling failed |
| Failed, detail `32` | Save failed, but reboot scheduled |
| Failed, no reboot-pending detail | Save and reboot scheduling both failed |

A failed save does not determine the next boot's configuration. Boot validates the actual flash record and loads it
if valid; otherwise it uses defaults. Hosts MUST reconcile failures and MUST NOT automatically replay failed or
uncertain saves.

## Using the API

The settings API owns persistence and synchronization, not transport framing or wireless lifecycle policy.
The low-level save API does not schedule reboot or enable a radio.

### Module ownership

The owner-module design separates requests from their execution strategy:

| Component | Responsibility |
| --- | --- |
| Control | Authorize and decode requests, dispatch operations and encode results; never return stored secrets |
| Wi-Fi | Own SSID/password access, update and test strategy, retry policy and reported Wi-Fi state |
| Bluetooth | Own Bluetooth credential access, update strategy and reported Bluetooth state |
| Settings | Maintain the one editable cache, validate records, serialize access and persist to flash |

Wi-Fi credential edits go through the Wi-Fi owner, which serializes the cache update with its retry policy.
Control still uses copied credential reads; moving the remaining credential access and wireless policy behind
owner-module APIs is a subsequent phase. Owner modules MUST NOT
introduce independently editable credential caches. Global save/discard must coordinate with owner updates and
reconcile their operation metadata with the resulting settings.

After boot, runtime credential edits and reload/save operations MUST use control admission. A pending operation
excludes later edits and reloads through completion. Management reads credential-presence metadata within this
reservation before saving, so its successful response describes the saved configuration without adding response
outputs to the persistence API. Flash I/O still runs without the application or owner locks held.

### Copied reads

- `zf_settings_read_wifi()` copies SSID, its length, a NUL-terminated password and its length under one
  mutex acquisition for firmware Wi-Fi use. Its password buffer holds at most 63 bytes plus the terminator.
- `zf_settings_read_ble_key()` copies the opaque Bluetooth credential and its length for firmware use.
- Both reads accept null for unneeded outputs. Omit the password or key buffer for lengths-only reads;
  no secret bytes are copied. Supplied SSID, password and key buffers must hold `ZF_SSID_MAX_BYTES`,
  `ZF_WIFI_PASSWORD_SIZE` and `ZF_BLE_KEY_MAX` bytes respectively; unused bytes are zero-filled.
- Secret-bearing copies MUST be cleared after use and MUST NOT be placed in host responses or logs.

No read returns a pointer into the cache. Temporary consumer copies and load/write buffers are not additional
editable caches.

### Paired Wi-Fi writes

`zf_settings_write_wifi()` validates and replaces the complete SSID/password pair under one mutex acquisition.
Invalid input or contention leaves both values unchanged. There are no independent settings setters for either
field; the owner supplies the whole pair, including an empty password for an open network.

`zf_settings_clear_wifi()` clears both cached Wi-Fi credentials together, without changing Bluetooth credentials or
flash. Only a later save persists the cleared pair.

### Locking and availability

One internal mutex covers every RAM access and the complete flash read/write operation, including validation,
readback verification and cache publication. Settings does not acquire the application or radio-module locks.
The mutex protects individual API calls; owners must coordinate operations spanning multiple calls.

All cache and persistence operations are thread-only and attempt the mutex without waiting. Contention rejects
the operation without changing the cache or read outputs. Flash drivers MUST NOT reenter settings from an
admitted operation. Callers MUST check results; unavailable data MUST NOT be reported as absent credentials or
successful defaults.

Load reads into a temporary stack record, validates it, then publishes the whole record or complete defaults.
Save keeps exclusive ownership until verification or failure recovery finishes. Both perform blocking flash I/O
after admission and MUST run outside the management loop, without the application or another module lock held.
Ordinary copied reads and edits do not wait for that I/O. Automatic Wi-Fi joins defer when settings are unavailable.

USB availability during these operations is defined by the
[control and read rules](usb-hid.md#report-id-20-control-command--result).

### Validation and errors

Credential writes validate all requested values before changing the cache. Callers MUST check every result.
All settings APIs return zero on success or a negative errno; invalid writes and mutex contention are distinct.

| API outcome | Return value |
| --- | --- |
| Read/write/clear/save succeeds; load finds valid or erased flash | `0` |
| Invalid credential write | `-EINVAL`; cache unchanged |
| Any operation rejected because another thread owns the mutex | `-EBUSY`; cache and output arguments unchanged |
| Load detects an invalid record | `-EBADMSG` |
| Flash driver fails | Negative errno; unexpected positive errors become `-EIO` |

Load and save reserve `-EBUSY` for admission failure. A busy flash driver instead returns `-EIO`, distinguishing an
admitted failure that loaded defaults from a rejected operation that left the cache unchanged.

## Saving

`zf_settings_save(void)` persists the complete cache with no inputs or response outputs. It is the only runtime
firmware settings flash writer. Every admitted save attempts flash I/O, even
when the cache matches flash or contains defaults; this can repair an erased or invalid record.

The persistence operation:

1. Copies the cache and prepares the record header and CRC.
2. Checks that the first erase page starts at the partition boundary, fits within it and holds the write buffer.
   The driver's write alignment must divide 256 bytes and align with the page start.
3. Erases that page, writes the record in a zero-padded 256-byte buffer, then reads it back in 32-byte chunks.
4. Requires a byte-for-byte match of the entire padded buffer and clears credential-bearing scratch buffers.

Management runs this blocking operation on a dedicated work queue. The Zephyr ESP32 flash driver suspends the cache
and serializes SPI-flash access while erasing and programming, so other threads and radio interrupts may be delayed.
Management save and discard may initially report Pending; USB holds the terminal result until read and rejects
new SET requests while the operation is pending or that result is unread.

Flash operations that reach erase/program emit an informational duration entry. It spans erase, programming and
verification; it excludes lock acquisition, flash-area opening and transport response delivery. This is observability,
not a response-time guarantee; measure complete host response and concurrent read delay separately.

### Power loss and write lifetime

There is a single copy: saving is **not power-loss atomic**. An interrupted erase/program can destroy the old record.
Even a reported failure does not prove flash is unchanged, because programming or verification can fail after erase.
The lifecycle above defines recovery; old values are not guaranteed to survive.

One sector and no wear leveling are used because saves are infrequent user actions. If old values must survive power
loss, or writes become frequent, upgrade to a dual-sector journal or Zephyr ZMS/NVS.

## Record format

The record occupies 173 bytes at the start of the settings sector. Offsets and sizes below are bytes; multibyte
integers are little-endian. Credential fields are length-delimited and unused field bytes MUST be zero.

| Offset | Size | Content |
| --- | --- | --- |
| 0 | 4 | magic `EFCF` |
| 4 | 2 | format version (`1`) |
| 6 | 2 | record size (`173`) |
| 8 | 1 | Wi-Fi SSID length (`0`–`32`) |
| 9 | 32 | Raw Wi-Fi SSID bytes; unused bytes zero |
| 41 | 1 | Wi-Fi password length (`0` or `8`–`63`) |
| 42 | 63 | Password bytes; unused bytes zero |
| 105 | 1 | Bluetooth credential length (`0`–`63`) |
| 106 | 63 | Opaque Bluetooth credential bytes; unused bytes zero |
| 169 | 4 | CRC-32 (IEEE, reflected) of bytes 0–168 |

An empty SSID disables automatic Wi-Fi connection and clears the password; an empty password with a nonempty SSID
selects an open network. An empty Bluetooth credential disables Bluetooth. SSIDs and Bluetooth credentials may
include zero bytes; passwords may not. A nonempty password requires a nonempty SSID. USB password input is stricter
than storage and requires printable ASCII.

Validation MUST check magic, version, record size, CRC, credential lengths, the SSID/password relationship and zero
padding. An erased record contains only `0xFF` bytes. No fields from an invalid record may be applied.
The persistent record version is independent of HID/BLE payload versions and firmware semantic version.
After release, incompatible format changes MUST increment it and explicitly define migration or default-reset
behavior; they MUST NOT silently reinterpret a previous record.

The Bluetooth credential is not currently used to authenticate Bluetooth: the current Bluetooth service exposes
public device information.

CRC-32 uses the reflected IEEE polynomial `0xEDB88320`, initial value `0xFFFFFFFF` and final XOR `0xFFFFFFFF`.
It covers bytes 0-168; the result occupies bytes 169-172 in little-endian order.
The check value for ASCII `123456789` is `0xCBF43926`. CRC detects corruption, not malicious modification or
credential authenticity.

Flash is **unencrypted**. Physical, UART-download or JTAG access can recover credentials, and erasing settings
clears them. ESP32-S3 flash encryption is not enabled by this starter.

## Flash reservation

The record lives at offset `0` of the devicetree `storage_partition`. On the `esp32s3_devkitc/esp32s3/procpu`
target, the N16R8 partition layout reserves one 4 KiB sector at `0xFB0000`.
The separate SSH key partition is described in the [diagnostic shell guide](../guides/diagnostic-shells.md#key-storage-and-recovery).
The offset comes from board configuration, not a fixed application address.
The build rejects overlap with any read-only partition on the same flash device.

- The build uses ESP simple boot, so the image is flashed at `CONFIG_FLASH_LOAD_OFFSET` (`0x0`).
  Build validation rejects a firmware image that would reach `storage_partition`.
- The standard flashing procedure avoids a full-chip erase, so normal uploads keep saved settings. A full-chip
  erase, or a different partition table, clears them.

A board or partition table without `storage_partition` does not build.

All Raspberry Pi Pico boards reserve one 4 KiB settings sector at `0x100000`, directly after the 1 MiB code
partition, and a 12 KiB SSH key partition at `0x101000`-`0x103fff`. The remaining flash is unallocated.
Builds without SSH leave the key partition unused. Settings saves rewrite only the settings sector; UF2 flashing
writes only the image's blocks.

STM32 images boot directly from internal flash at `0x08000000`, without MCUboot.
Blackpill reserves flash-relative `0x60000`-`0x7FFFF` for settings and limits code to 384 KiB.
NUCLEO reserves `0x1E0000`-`0x1FFFFF` and limits code to 1920 KiB. Each reserved region is one 128 KiB erase sector;
the record occupies its first 173 bytes. A settings save erases that full sector, not an assumed 4 KiB page.
Program only image sectors and avoid mass erase to retain settings.

To clear ESP32-S3 settings, erase only the first settings sector from an initialized workspace:

```sh
python -m esptool --chip esp32s3 --port PORT erase-region 0xFB0000 0x1000
```

This removes all saved settings, including wireless credentials. Do not erase the full chip.

## System clock

The CPU clock is selected in the board's build-time devicetree configuration, not in settings. Select a clock
supported by the SoC and board; changing it requires rebuilding and reflashing. Report `3` exposes the running clock.
Pico images retain the devicetree build clock; Blackpill and NUCLEO use 96 MHz and 480 MHz respectively.

## Specification history

The initial record design was adapted from the
[PicoForge boot-settings design](https://github.com/djwinter29-oss/PicoForge/blob/5e615725b22714963c2d16ed56215042e1411553/docs/reference/settings.md)
at commit `5e615725b227`. This document defines the current contract.
