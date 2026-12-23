# ESP32-S3 SDMMC image: SD card and MSC, 2026-12-21

[Validation](../README.md) / ESP32-S3 SD card and MSC

**Passed:** The supplied card mounted at 40 MHz over SDMMC, a 32 MiB benchmark completed and cleaned up, USB MSC
exported and returned the same card, and removal/reinsertion remounted it without reboot or automatic USB export.

- Board: ESP32-S3-DevKitC-1 N16R8, UID `50787D173E8C0000`.
- Image: firmware 0.1.0, native SDMMC profile with USB MSC, benchmark, Wi-Fi and SSH enabled.
- Binary SHA-256: `e357a26fe91586b19b97cb1788e2258dcc250b9652763cec75d16f092f2dc893`.
- Card: SanDisk `SR64G`, OEM `SD`, serial `1621674823`, CID
  `03534453523634478660A8CB47016BEF`; 63,864,569,856 bytes, exFAT.
- Client: ZephyrForge Python dashboard on loopback port 8001, using its status and control API.

The initial status was fresh and showed firmware ownership, an initialized exFAT volume and no pending MSC
transition. The 32 MiB temporary file benchmark wrote 33,554,432 bytes in 3,595 ms
(9,333,638.94 bytes/second), read and verified the same bytes in 2,747 ms (12,214,937.02 bytes/second), and finished
at 100% with no mismatches, filesystem error, cleanup error or remaining `EFTEST.BIN`.

MSC export was admitted and settled with USB ownership. Linux reported the same 59.5 GiB exFAT block device;
a read-only mount listed `System Volume Information` and its two metadata files. The drive was unmounted and ejected
by the operating system before return. Firmware then reported the same CID, initialized exFAT volume and no pending
or rejected MSC request.

The card was removed while the board remained powered and connected. Fresh status reported known absence with no
MSC ownership. After reinserting the same card, firmware remounted the original CID without reboot and without
automatically exporting it to USB.

## Coverage

- Mount: **Passed**
- 32 MiB benchmark and cleanup: **Passed**
- USB MSC export, read-only listing, OS eject and return: **Passed**
- Optional removal and reinsertion: **Passed**
- Browser visual presentation: **Not run**
- SSH: Not repeated; see `2026-12-21-esp32s3-sdmmc-ssh.md`
