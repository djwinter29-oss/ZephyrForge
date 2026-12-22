# Pico W SDMMC: standard-speed four-bit card, 2026-12-21

[Validation](../README.md) / Pico W four-bit SDMMC

**Passed:** The card mounted and a 32 MiB write/read verification completed in four-bit standard-speed mode.

- Board and profile: Raspberry Pi Pico W, `pico_w`, `sdmmc`.
- Image: firmware 0.1.0, local changes based on `469f61f`, with the Zephyr SD bus-width backport and
  `sdmmc-active-low-legacy.overlay`; UK Wi-Fi country configuration.
- UF2 SHA-256: `aeccb0aff1a88a77fccb174ad7c8dba1f27a5df2c92783f38bbeecd083757016`.
- Card: SanDisk `SR64G`, 63,864,569,856 bytes, exFAT; adapter model not established.
- Client: Python dashboard on loopback; Raspberry Pi Debug Probe for programming and non-halting inspection.

The adapter's detect signal was low with the card inserted and high with it removed. The custom image requests a
25 MHz ceiling and active-low detection with an MCU pull-up. After insertion with power disconnected, fresh status
reported an initialized exFAT volume. A non-halting driver-state read showed four-bit width, standard-speed timing
and an actual 20,833,333 Hz clock.

The authorized 32 MiB test wrote 33,554,432 bytes in 11,769 ms and read and verified the same amount in 60,244 ms.
It reported zero mismatches, no filesystem or cleanup error and no remaining test file.

## Read-speed investigation

Three additional authorized 32 MiB tests used temporary timing-instrumented images with the same board and storage
configuration. Each passed with zero mismatches and no test file remaining. The second test took 60.5 s to read and
verify, with 1,151 read requests and 1,151 attempts, no request failures and no CRC failures. Its measured receive-loop
time included 36.4 s inside decoding and copying and 9.9 s in polling; these are elapsed times, including any
preemption and instrumentation overhead, not CPU-only profiles.

The final, more heavily instrumented test took 63.2 s to read and verify. Within its decode calls, measured elapsed
time was 25.9 s in CRC calculation and 11.3 s copying. During the write phase, the same measurements were 5.9 s for CRC
and 2.9 s for copying. These differences identify where time accumulates but do not establish why reads are slower or
demonstrate a performance fix.

## CRC microbenchmark, 2026-12-22

A temporary standalone, non-storage image measured four-lane CRC prototypes on the same Pico W at 200 MHz. It used
the 2 KiB byte lookup, checked variants against a bit-serial reference for block sizes from 4 to 512 bytes and all
four byte alignments, and timed 4,096 iterations of a 512-byte block per measurement. The image had no Wi-Fi or
filesystem, and the card was removed. Medians of three rounds were:

| Variant | CRC only | CRC and copy |
|---|---:|---:|
| Current byte loop, separate tables and `memcpy` | 201.36 ms | 218.28 ms |
| Four-byte unrolling, separate tables and `memcpy` | 171.65 ms | 188.75 ms |
| Paired table, byte loop and `memcpy` | 210.75 ms | 227.83 ms |
| Byte loop with fused byte copy | 252.72 ms | 263.21 ms |
| Paired table and four-byte unrolling with `memcpy` | 181.93 ms | 199.02 ms |
| Paired table, four-byte unrolling and fused byte copy | 255.57 ms | 281.79 ms |
| Paired table, four-byte unrolling and fused four-byte copy | 232.02 ms | 489.04 ms |

These are isolated codec timings from one boot, not SD or filesystem throughput. They do not measure DMA, Wi-Fi
contention, or RP2350 behavior. The previous firmware was restored and verified after the test.

## Unrolled byte-LUT storage benchmark, 2026-12-22

One 64 MiB write/read verification ran on the same Pico W and card with the four-byte-unrolled 2 KiB CRC lookup.
The build used 16-sector batches, a 200 MHz system clock, a 50 MHz SD clock setting and the UK Wi-Fi country
configuration. Its generated configuration matched the earlier byte-LUT benchmark build. The RP2040 clock is
overclocked; this single run does not qualify its reliability.

The test wrote 67,108,864 bytes in 10,747 ms (6.24 MB/s) and read and verified them in 12,854 ms (5.22 MB/s).
It passed with zero mismatches, no reported error and no remaining test file. The firmware reported 228,664 bytes
of static RAM in use. The UF2 SHA-256 was
`4e2c0de52ae5fdad46bb60f56f6289f4e9e5102516abf9a02a1962551ba9f2c7`.

The earlier non-unrolled byte-LUT build measured 5.75 MB/s write and 4.77 MB/s read in one 64 MiB run. These
single-run results suggest higher throughput with the new image, but do not establish repeatability or isolate
the cause of the difference.

## Coverage

- Four-bit initialization, mount, write/read verification and cleanup: **Passed** for this setup.
- High Speed: **Failed** during earlier diagnostic initialization before four-bit negotiation; cause not established.
- USB MSC export and operating-system eject: **Not run**.
- Removal and reinsertion with the final image: **Not run**.
