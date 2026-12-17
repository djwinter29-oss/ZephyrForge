# Boot settings

[Documentation](../README.md) / Reference / Boot settings

Settings use one mutable RAM cache and one flash record: edit the cache, reload to discard, and save to persist.

- [Lifecycle](#ram-copy-lifecycle): boot, edits, discard, save and reboot.
- [API usage](#using-the-api): locking, borrowed data and errors.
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
| Accepted edit | Requested value; changing the SSID also clears its password | Unchanged |
| Rejected edit or busy load/save admission | Unchanged | Unchanged by the rejected operation |
| Successful save | Current values retained | Written and verified |
| Failed admitted save | Complete defaults | May retain an older record, contain the new record, or be invalid |

Settings reports read this cache, not flash. Pending values or defaults in a report do not confirm persistence.

### Boot sequence

Call `zf_settings_load()` before settings consumers start; see the
[startup order](../development/architecture.md#lifecycle-and-failure-handling). Loading reads the record at the
partition start and validates it as a whole. Fields MUST NOT be applied partially, and loading MUST NOT write flash.
Invalid records and read failures return an error and are logged at boot.

Previous development records are incompatible; upgrading loads defaults and requires reconfiguring credentials.

### Editing, testing and discarding

Management opcodes `6`–`8` edit the cache directly. Opcode `9` tests its Wi-Fi credentials without saving.
Opcode `10` cancels the test and reloads flash, discarding **all** unsaved settings, not just Wi-Fi edits.

If reload fails, defaults replace the cache and obsolete edit metadata is cleared, but the operation reports Failed.
If work submission or admission fails before reload, cached edits remain.

Automatic Wi-Fi joins read a consistent credential snapshot. They are blocked after SSID changes, accepted password
edits, defaults resets or failed settings flash I/O. This is a latch, not a comparison with flash: even writing the
same password blocks retries. Only a successful load or save clears it.

### Save and reboot

Management opcode `5` attempts a reboot after every accepted save attempt, whether saving succeeds or fails.
Settings handles failure within its save operation; management resets defaults if work submission fails before
that operation starts. If independent settings flash I/O is active, a defaults reset is rejected and logged rather
than modifying its cache.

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

The public API provides load, save, credential getters/setters, a defaults reset and the Wi-Fi retry-blocking query.
The low-level save API does not schedule reboot.

### Locking and borrowed data

- After boot initialization, callers MUST hold the application lock for getters, setters, defaults reset and the
  retry-blocking query. Boot getters may be read without it before concurrent consumers start.
- Getters return borrowed pointer/length pairs. A pointer MUST NOT be used after releasing the lock.
  Passwords are not necessarily NUL-terminated; consumers needing strings use a 64-byte buffer for at most 63 bytes.
- Call load and save **without** the application lock, in a thread where blocking is permitted. They acquire it
  internally, release it during flash I/O, and reject concurrent settings operations.
- During flash I/O, setters reject changes and readers continue to see the current cache. Temporary I/O snapshots
  do not constitute a second editable cache.

### Validation and errors

Each writer MUST validate all requested values before changing the cache and check every setter's boolean result.
Setters and defaults reset return `false` when flash I/O is active; setters also return `false` for invalid input.

| API outcome | Return value |
| --- | --- |
| Load valid or erased flash; save succeeds | `0` |
| Load/save rejected because settings flash I/O is already active | `-EBUSY`; cache unchanged |
| Load detects an invalid record | `-EBADMSG` |
| Flash driver fails | Negative errno; unexpected positive errors become `-EIO` |

Load reserves `-EBUSY` for admission failure. A busy flash read instead returns `-EIO`, distinguishing a failed read
that loaded defaults from a rejected operation that left the cache unchanged.

## Saving

`zf_settings_save()` is the only runtime firmware settings writer. Every admitted save attempts flash I/O, even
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
not a response-time guarantee; measure complete host response and concurrent read delay using the
[qualification procedure](../validation/firmware-qualification.md).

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
The separate SSH key partition is described in the [diagnostic shell guide](../guides/console.md#key-storage-and-recovery).
The offset comes from board configuration, not a fixed application address.
The build rejects overlap with any read-only partition on the same flash device.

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
