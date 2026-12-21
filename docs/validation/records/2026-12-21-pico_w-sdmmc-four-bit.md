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

## Coverage

- Four-bit initialization, mount, write/read verification and cleanup: **Passed** for this setup.
- High Speed: **Failed** during earlier diagnostic initialization before four-bit negotiation; cause not established.
- USB MSC export and operating-system eject: **Not run**.
- Removal and reinsertion with the final image: **Not run**.
