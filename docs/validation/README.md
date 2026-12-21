# Hardware validation

[Documentation](../README.md) / Validation

The [manual checks](firmware-qualification.md) cover the supplied SD card and SSH over Wi-Fi. Dashboard review
is visual only. Results apply to the recorded setup, not to other cards, boards or images. Software checks and
successful builds do not establish hardware behavior. No target is production qualified.

## Board coverage

| Target | Recorded checks | Not yet recorded |
| --- | --- | --- |
| ESP32-S3-DevKitC-1 N16R8 | [SSH over Wi-Fi](records/2026-12-21-esp32s3-sdmmc-ssh.md) | SD mount, benchmark, USB MSC export and return, optional card reinsertion and visual dashboard check on this image |
| Pico family and STM32 | No manual results here | Supplied-card and visual dashboard checks; SSH is outside the supported scope |

## Validation records

- 2026-12-21: [ESP32-S3 SDMMC image: SSH over Wi-Fi](records/2026-12-21-esp32s3-sdmmc-ssh.md)
