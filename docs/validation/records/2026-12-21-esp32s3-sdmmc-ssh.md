# ESP32-S3 SDMMC image: SSH over Wi-Fi, 2026-12-21

[Validation](../README.md) / ESP32-S3 SSH

**Passed:** OpenSSH on a Raspberry Pi authenticated with the authorized client key over Wi-Fi. The board
displayed `ZephyrForge>`, returned the command list for `help` and displayed the prompt again.

- Board: ESP32-S3-DevKitC-1 N16R8, native SDMMC image with Wi-Fi and SSH enabled.
- Image: Zephyr build `41d10b597304`, 885,636 bytes. esptool 5.7.0 verified the write and reset the board.
- Binary SHA-256: `e357a26fe91586b19b97cb1788e2258dcc250b9652763cec75d16f092f2dc893`.

The first connection was unavailable after reset. Strict host checking then rejected the unrecognized address.
The presented fingerprint matched the previously saved board identity. After verifying that match, the client
connected with strict checking enabled. The first scripted session showed only the prompt; sending `help` after
startup returned the command list. The client timeout ended both sessions; clean logout was not verified.

No SD card, benchmark, removal/reinsertion or visual dashboard result was recorded for this image.
