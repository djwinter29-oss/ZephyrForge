# Firmware hardware tests

Place target-side hardware-in-the-loop tests in this directory. Each test must build and run as firmware on the target
and use only Zephyr and ZephyrForge firmware interfaces.

Firmware hardware tests must not import, execute, or otherwise depend on the Python bridge, .NET bridge, dashboards,
Direct frontend, or host report codecs. A test may require a serial console, debugger, or external measurement
instrument, but its setup, assertions, and pass/fail result remain part of the firmware test.

Keep host-driven USB qualification under the repository-level `tests/hardware/` runner. That is host integration
coverage, not a firmware hardware test, and must not be moved here or called by firmware test commands.
