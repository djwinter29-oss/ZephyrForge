# Pico W SD-over-SPI benchmark, 2026-12-22

[Validation](../README.md) / Pico W SPI benchmark

**Passed:** The card mounted and a 64 MiB write/read verification completed over SPI.

- Board and profile: Raspberry Pi Pico W, `pico_w`, `sd-spi`.
- Image: firmware 0.1.0, UK Wi-Fi country configuration, 200 MHz system clock, 25 MHz SPI clock setting and
  32 KiB benchmark chunks.
- UF2 SHA-256: `69fae0bc194c4a4769b493703feab47b10f7d34adf1c3490f2c4993e00f23505`.
- Card: SanDisk `SR64G`, 63,864,569,856 bytes, exFAT, with the same socket and wiring used for the earlier
  [SDMMC run](2026-12-21-pico_w-sdmmc-four-bit.md#unrolled-byte-lut-storage-benchmark-2026-12-22).
- Client: Python dashboard on loopback; Raspberry Pi Debug Probe for programming.

The SPI image was flashed and verified with the card removed. After reinsertion with power disconnected, fresh
status reported SPI mode and an initialized exFAT volume. The test wrote 67,108,864 bytes in 42,752 ms
(1.57 MB/s) and read and verified them in 39,963 ms (1.68 MB/s). It passed with zero mismatches, no reported error
and no remaining test file. The firmware reported 217,720 bytes of static RAM in use.

The earlier four-bit SDMMC image measured 6.24 MB/s write and 5.22 MB/s read in one 64 MiB run on the same card.
The images use different storage drivers and clock settings; these single runs do not establish repeatability.
The RP2040 runs above its rated frequency; this test does not qualify reliability.
