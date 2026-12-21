# Manual firmware checks

[Documentation](../README.md) / [Validation](README.md) / Manual checks

Check the supplied SD card and, on an SSH-enabled ESP32-S3, the diagnostic shell over Wi-Fi. Use the dashboard
for visual checks only. No automated runner, card matrix or repeated stress runs are required.

## Before testing

- Confirm the board, installed image, [SD wiring](../hardware/sd-card-wiring.md) and authorized actions with the
  bench owner. Flashing, changing network settings, writing the card, exporting it over USB and removing it each
  need permission.
- Use a backed-up card safe for test writes. Otherwise skip the benchmark and USB export. Never format or
  repair the card as part of the check.
- [Connect the dashboard over USB](../guides/dashboard-use.md#connect-over-usb). Visually check that the selected
  board and relevant status fields are readable and update as the device state changes. Note stale or misleading
  displays separately from hardware failures.

## SD card

1. **Mount:** Insert the card and wait for fresh Storage status. Check that firmware owns the card, the volume
   mounts and the displayed capacity is plausible. Card detection alone is not a successful mount.
2. **Benchmark:** Follow [Run a benchmark](../guides/sd-card.md#run-a-benchmark) once. Use 32 MiB if space allows,
   otherwise choose a smaller size. Keep power and the card connected. Watch for write and read/verify progress,
   then check for a successful final result, no verification or cleanup errors and a return to mounted status.
   Record the size and displayed rates, not a speed target.
3. **USB mass storage (MSC), if enabled:** With the card idle, follow [Export or return a card](../guides/sd-card.md#export-or-return-a-card)
   once. Choose **Enable USB drive** and reconnect the dashboard to the same board after the brief USB disconnect
   if needed. Wait for Storage to show USB ownership, then check that the host can open the drive and list its
   contents. **Safely eject the drive in the operating system** before choosing **Return to firmware**. Confirm
   that firmware owns the same card and the volume mounts again.
4. **Optional removal and reinsertion:** Only when idle, with no I/O, USB export or handoff in progress, remove
   the card once. Check that Storage shows no card. Reinsert the same card and check that it mounts again under
   firmware ownership without a reboot or automatic USB export.

If a check fails, times out or disconnects unexpectedly, stop. Do not repeat the command or pull the card to recover. Follow
[dashboard recovery](../guides/dashboard-use.md#recover-after-a-timeout) and the
[benchmark cleanup instructions](../guides/sd-card.md#cancel-or-clean-up).

## SSH over Wi-Fi

1. Confirm the board has an IPv4 address on the approved [Wi-Fi network](../guides/wireless.md#wi-fi).
2. Follow the [SSH connection guide](../guides/console.md#connect) with the matching client key. Keep host-key
   checking enabled. Stop and investigate an unexpected identity change.
3. At `ZephyrForge>`, enter `help`. Check that the command list appears and the prompt returns. An open port
   alone does not count. To disconnect with OpenSSH, press Enter, then type `~.`.

## Record the run

Save each run in `docs/validation/records/YYYY-MM-DD-<board>-<storage>-<topic>.md`. Use the test date and the
installed image's [build options](../development/firmware-build.md#build-with-the-wrapper): copy the `--board`
identifier exactly (including underscores) and use `sdmmc`, `sd-spi` or `none` for `--storage`, even for SSH
checks. Use lowercase letters and digits for the topic, with hyphens between words.

Examples: `2026-12-21-esp32s3-sdmmc-ssh.md` and `2026-12-21-pico_w-sd-spi-sd-card-msc.md`.
If the filename already exists, append `-2`, `-3`, etc. before `.md` rather than overwriting an earlier result.

Link the new record from [Validation records](README.md#validation-records), newest first. Include the board,
image identity, supplied card and bus if used, dashboard or SSH client, and each check's outcome. Distinguish
passed, failed, inconclusive and not run. Note errors and recovery steps. Omit credentials and key material.
