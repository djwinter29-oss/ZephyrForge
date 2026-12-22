# Pico W SDMMC and SSH, 2026-12-22

[Validation](../README.md) / Pico W SDMMC and SSH

**Partial:** The baseline combined image booted, connected to Wi-Fi and served an authenticated SSH shell with the
card absent. It mounted a card and completed three 32 MiB verification benchmarks, but did not meet the requested
approximately 5 MiB/s throughput. A later production-source build and its results are recorded below.

- Board and profile: Raspberry Pi Pico W, `pico_w`, `sdmmc`, Wi-Fi and SSH enabled.
- Image: firmware 0.1.0, commit `706ff19`, UK Wi-Fi country configuration, 200 MHz system clock; USB MSC and
  benchmark enabled. The linker left 22,656 bytes of RAM unallocated after heap reservations.
- UF2 SHA-256: `30419e0f81fd072d82808c1c30e794a8b6127c85ffcd539c334150ec9026c909`.
- Client: Python dashboard on loopback and OpenSSH with strict host-key checking; Raspberry Pi Debug Probe for
  programming.

The image was flashed and verified without erasing the settings or SSH key partitions. With the card physically
absent, fresh storage status reported known absence and an idle benchmark. Wi-Fi initially reported a failed
connection, then connected on a subsequent automatic attempt. An authenticated SSH session returned the `help`
command list and prompt. The device remained connected with fresh telemetry and storage status afterward.

## Coverage

- Boot, Wi-Fi connection and SSH `help`, no card: **Passed**.
- SD card mount and data verification with Wi-Fi connected and SSH enabled: **Passed**. The exFAT SanDisk SR64G
  card completed three 32 MiB runs with zero mismatches; the last two left no test file. The reported write/read
  rates were 2.02/3.39, 2.01/3.43 and 2.02/3.44 MiB/s, respectively. A non-halting driver-state read showed a
  four-bit bus at 50 MHz with fast mode enabled.
- SSH command during SD I/O: **Not run**.
- USB MSC handoff: **Not run**.

## 8 KiB transfer diagnostic

A temporary image changed the benchmark transfer size from 4 KiB to 8 KiB and left 18,560 bytes of RAM unallocated
after heap reservations, below the requested 20 KiB. Its UF2 SHA-256 was
`e6ec7e10330aaaf300392bf3fd4e12fc10703299dd2088c5d5bc1c4ed1a3d499`. A 32 MiB run completed with Wi-Fi connected,
SSH enabled, zero mismatches and no remaining test file: **3.13 MiB/s write, 5.31 MiB/s read**.

An instrumented 8 KiB run spent approximately 3.98 seconds ending multi-block writes and 1.85 seconds waiting for
individual data phases, within a 10.53-second write phase. Separate instrumented block-count and pre-erase
experiments passed verification but did not improve write time: 10.76 and 10.58 seconds, respectively. Timing
includes instrumentation and possible preemption.

A subsequent temporary 32 KiB heap-buffer image crashed in the allocator during benchmark preparation because its
requested alignment was smaller than pointer alignment. Debugger inspection placed the fault before the benchmark
file was opened. The 8 KiB image above was reflashed and verified; the card remounted and Wi-Fi reconnected.

## Corrected heap-buffer experiments

The corrected temporary image requests an alignment suitable for both the media and the allocator. A 32 MiB run
with a 32 KiB buffer completed in 5,913 ms write and 6,913 ms read: **5.41 MiB/s write, 4.63 MiB/s read**.
Verification reported zero mismatches and no remaining test file. An authenticated SSH `help` command and prompt
completed during the write phase. Another 32 MiB run measured 5.56 MiB/s write and 4.67 MiB/s read.

The linker left 26,752 bytes unallocated after reserved heaps. The buffer temporarily uses 32 KiB of the 64 KiB
system heap: a non-halting sample during one run showed 19,112 heap bytes free, versus approximately 51,888 when
idle. Linker-unallocated RAM is not runtime heap availability.

A separate 28 KiB candidate completed two 32 MiB runs with zero mismatches and no remaining file. One measured
4.73 MiB/s write and 4.55 MiB/s read; with an SSH `help` command during writing, the other measured 4.51 MiB/s
write and 4.56 MiB/s read. The full SSH prompt returned during the write phase.

## Production-source build

The combined build with a 32 KiB temporary heap buffer left 26,752 bytes unallocated after reserved heaps.
Its UF2 SHA-256 was `e453c090f615ffb0e3a8f9be9cb50ccbce45b58c54d4be1b215b885a72e8a929`.
It was flashed and verified without erasing the settings or SSH-key partitions.

A 32 MiB run completed in 5,568 ms write and 6,866 ms read: **5.75 MiB/s write, 4.66 MiB/s read**.
An established authenticated SSH session returned `help` and its prompt during writing. A 64 MiB run completed
in 10,766 ms write and 13,750 ms read: **5.94 MiB/s write, 4.65 MiB/s read**. Both runs verified without
mismatches or a remaining test file.

A new SSH connection attempt during the 64 MiB run failed with `No route to host`. The board continued to report
Wi-Fi connected; ping initially failed after the run, then recovered, and authenticated SSH `help` succeeded.
The cause of the temporary reachability failure was not established. After confirming network reachability, a
second 64 MiB run accepted a new SSH connection and returned `help` during writing; the shell prompt appeared
about 14 seconds after the connection began. That run completed with zero mismatches and no remaining test file,
at **3.87 MiB/s write and 4.67 MiB/s read** while the connection was being established.

These are functional observations, not throughput or reliability qualification. The RP2040 runs above its rated
frequency; the
[experimental SSH limitations](../../guides/diagnostic-shells.md#ssh) still apply.
