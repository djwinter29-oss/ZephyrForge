# Pico W integrated experimental SSH, 2026-12-22

[Validation](../README.md) / Pico W integrated experimental SSH

**Passed:** An authenticated SSH shell returned `help` using the host key provisioned by the earlier prototype.

- Board and profile: Raspberry Pi Pico W, `pico_w`, no SD storage; the card was absent.
- Image: experimental firmware built from the project source with UK Wi-Fi country configuration and a 200 MHz
  system clock, using Pico HAL revision `562b41e10a1d8b1a761b253b107c5c6a84cf4535`.
- UF2 SHA-256: `cc24002cbc9e583b8d032ca6e4c0557d76078d240ff1a2e5ddc2a96f551111e6`.
- Client: OpenSSH on the trusted Wi-Fi network; Raspberry Pi Debug Probe for programming.

The image was flashed and verified without erasing the SSH key partition. After startup, the first SSH connection
timed out. The board subsequently answered ping, and a second connection passed strict host-key checking and
public-key authentication; `help` returned the command list and prompt. The image used 254,784 bytes of static RAM.

This checks functional behavior, not the security suitability of the experimental random source. SDMMC and SPI
SSH profiles were not tested. The 200 MHz RP2040 clock is over its rated frequency.
