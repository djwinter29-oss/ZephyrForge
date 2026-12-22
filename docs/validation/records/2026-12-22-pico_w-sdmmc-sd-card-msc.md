# Pico W SDMMC: card and USB MSC, 2026-12-22

[Validation](../README.md) / Pico W SD card and MSC

**Passed:** The card mounted, a 32 MiB benchmark completed and cleaned up, USB MSC exported and returned the card,
and removal and reinsertion remounted it without reboot.

- Board and profile: Raspberry Pi Pico W, `pico_w`, `sdmmc`.
- Image: firmware 0.1.0, four-byte-unrolled 2 KiB CRC lookup, 16-sector batches, UK Wi-Fi country configuration,
  200 MHz system clock and 50 MHz SD clock setting; SSH not enabled.
- UF2 SHA-256: `4e2c0de52ae5fdad46bb60f56f6289f4e9e5102516abf9a02a1962551ba9f2c7`.
- Card: SanDisk `SR64G`, 63,864,569,856 bytes, exFAT.
- Client: Python dashboard on loopback; Linux host for USB MSC.

The dashboard showed live telemetry and a ready exFAT volume with plausible capacity. The 32 MiB test wrote
33,554,432 bytes in 5,421 ms and read and verified them in 6,420 ms. The dashboard displayed 5.90 MiB/s write and
4.98 MiB/s read. The run passed with zero mismatches, no filesystem error and no remaining test file.

USB ownership settled after export. Linux mounted the exFAT volume read-only and listed its root directory. The host
unmounted and ejected the drive before return; firmware then remounted the same card with no pending or rejected
handoff. After removal while idle, fresh status reported the card absent. Reinserting it remounted the same card
without reboot or automatic USB export.

## Coverage

- Dashboard display and telemetry: **Passed**
- Mount, 32 MiB benchmark and cleanup: **Passed**
- USB MSC export, read-only listing, OS eject and return: **Passed**
- Removal and reinsertion: **Passed**
- SSH: **Not run**, not enabled in this image.

The RP2040 runs above its rated frequency; this single run does not qualify reliability.
