# Portable tests

To find a unit test, replace `firmware/src/` with `firmware/tests/ztest/portable/` and keep the relative path.
For example, [settings/settings.c](settings/settings.c) tests [the settings implementation](../../../src/settings/settings.c).

The portable root builds the common unit tests. Management tests need separate Zephyr images because their
feature flags and test doubles differ. Look under `management/` for the module name:

- [control](management/control/) tests command handling.
- [control_boards](management/control_boards/) tests the same commands with different board capabilities.
- [report_builder](management/report_builder/) tests report composition, including builds without Wi-Fi.

Keep shared test doubles in [fakes/](fakes/) and suite-specific doubles beside their tests.
