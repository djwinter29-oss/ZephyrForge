# ESP32-S3 SD-over-SPI image: SD card and MSC, 2026-12-21

[Validation](../README.md) / ESP32-S3 SD-over-SPI card and MSC

**Passed:** The supplied card mounted at 25 MHz over SPI, a 32 MiB benchmark completed and cleaned up, USB MSC
exported and returned the same card, and removal/reinsertion remounted it without reboot or automatic USB export.

- Board: ESP32-S3-DevKitC-1 N16R8, UID `50787D173E8C0000`.
- Image: firmware 0.1.0, `--board esp32s3 --storage sd-spi`, with USB MSC and benchmark enabled.
- Binary: 745,716 bytes, SHA-256 `1d866408fc332795a079029e1aa5c551097579237f9c1e5a62c3e0cd0869d996`.
- Flash: esptool 5.7.0 wrote and verified the image on `/dev/ttyACM0`, then reset the ESP32-S3 without a full erase.
- Card: SanDisk `SR64G`, OEM `SD`, serial `1621674823`, CID
  `03534453523634478660A8CB47016BEF`; 63,864,569,856 bytes, exFAT.
- Client: ZephyrForge Python dashboard on loopback port 8001, using its status and control API.

After flashing, the card remained in its previous SDMMC electrical mode and did not initialize over SPI. It was
removed and reinserted to satisfy the required bus-change power cycle. Fresh status then reported the same CID,
initialized exFAT volume, 25 MHz SPI bus, firmware ownership and no pending MSC transition.

The 32 MiB temporary-file benchmark wrote 33,554,432 bytes in 22,543 ms
(1,488,463.47 bytes/second), read and verified the same bytes in 22,617 ms (1,483,593.40 bytes/second), and finished
at 100% with no mismatches, filesystem error, cleanup error or remaining `EFTEST.BIN`.

MSC export was admitted and settled with USB ownership. Linux reported the same 59.5 GiB exFAT block device;
a read-only mount listed `System Volume Information` and its two metadata files. The drive was unmounted and ejected
by the operating system before return. Firmware then reported the same CID, initialized exFAT volume and no pending
or rejected MSC request.

The card was removed while the board remained powered and connected. Fresh status reported known absence with no
MSC ownership. After reinserting the same card, firmware remounted the original CID in SPI mode without reboot and
without automatically exporting it to USB.

## Coverage

- SPI mount after required card power cycle: **Passed**
- 32 MiB benchmark and cleanup: **Passed**
- USB MSC export, read-only listing, OS eject and return: **Passed**
- Optional removal and reinsertion: **Passed**
- Browser visual presentation: **Not run**
- SSH: **Not tested** because the standard SD-SPI image does not include the optional SSH shell.
