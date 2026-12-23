# Zephyr patch policy

ZephyrForge is an application project, not a Zephyr fork. Prefer reporting defects upstream and carry the smallest
downstream patch only while the application cannot work safely or correctly without it.

A downstream patch must satisfy at least one of these conditions:

- Prevent data loss or an uncertain state-changing operation.
- Prevent unbounded blocking or unsafe buffer, DMA or interrupt lifetime.
- Avoid a demonstrated hardware failure that cannot be configured through a supported Zephyr interface.
- Preserve an observable application contract when information is lost or misreported inside a Zephyr driver boundary.

Protocol, compatibility, or diagnostic defects alone do not normally justify a maintained patch. Report them upstream
and tolerate them at the application boundary when they cannot cause the application or host to act on incorrect
state.

Every maintained patch must be minimal, tested against the pinned Zephyr revision, and linked to an upstream issue or
change. When the upstream fix lands in the pinned Zephyr version, remove the downstream patch and its obsolete
workarounds in the same change.

Patch series for each Zephyr version are continuously numbered and applied in filename order.

## Zephyr 4.5.0

| Patch | Purpose |
| --- | --- |
| [SD stack](v4.5.0/0001-sd-retain-cid.patch) | Retain the card's raw CID and prevent uncertain SD write replay. |
| [ESP32 pin drive](v4.5.0/0002-pinctrl-esp32-drive-strength.patch) | Allow pin configuration to specify output drive strength. |
| [STM32 SDMMC](v4.5.0/0003-stm32-sdmmc-cid-and-bounded-waits.patch) | Expose CID and bound transfer and card-ready waits. |
| [Wi-Fi scans](v4.5.0/0004-wifi-scan-failure-and-ssid.patch) | Preserve AIROC SSID bytes and report AIROC aborts and ESP32 scan retrieval errors. |
| [SD bus width](v4.5.0/0005-sdmmc-standard-speed-four-bit.patch) | Backport [upstream bus-width negotiation](https://github.com/zephyrproject-rtos/zephyr/commit/a89371997080751bedae9660322819b482c2e581) independently of High Speed. |
