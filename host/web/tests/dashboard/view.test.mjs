// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { normalizeStatus, renderStatus as renderServerStatus } from "../../src/js/dashboard/view.mjs";
import { operationState } from "../../src/js/dashboard/operation-state.mjs";
import { statusResponse } from "../../src/js/dashboard/api.mjs";

function withDocument(run) {
  const saved = globalThis.document;
  const elements = new Map();
  const element = selector => {
    if (!elements.has(selector)) elements.set(selector, { dataset: {}, textContent: "", value: "0", open: false,
      valueAsNumber: 32, setAttribute(name, value) { this[name] = value; },
      removeAttribute(name) { delete this[name]; },
      replaceChildren(...children) { this.children = children; } });
    return elements.get(selector);
  };
  globalThis.document = { querySelector: element, createElement: () => ({ children: [],
    append(...children) { this.children.push(...children); } }) };
  try { run(element); } finally { globalThis.document = saved; }
}

function snapshot() {
  return { connected: true,
    hardware: { product_name: "ZephyrForge", board_model: 1, mcu: "ESP32-S3", capabilities: 0x96,
      serial_number: "0102030405060708", ram_total_bytes: 524288, ram_reserved_bytes: 65536 },
    settings: { system_clock_mhz: 160, sdcard_profile: 0, storage_gpios: [12, 11, 13, 14, 15, 10],
      monitor_uart_index: 0, monitor_uart_tx_gpio: 43, monitor_uart_rx_gpio: 44, card_detect_gpio: 255 },
    self_test: null, self_test_stale: true,
    memory: { sample_valid: true, initialized: true, configured: true, presence_known: true, present: true },
    msc: { enabled: false, transition_pending: false }, filesystem_format: "exfat" };
}

test("memory summary never infers missing or invalid capacities from the board model", () => withDocument(el => {
  for (const value of [undefined, null, 0, -1, 1.5, Infinity, Number.MAX_SAFE_INTEGER + 1]) {
    renderServerStatus({ ...snapshot(), hardware: { ...snapshot().hardware,
      ram_total_bytes: value, psram_total_bytes: value, flash_total_bytes: value } });
    assert.equal(el("#memory-capacity").textContent, "-- MiB flash · -- MiB PSRAM");
  }
}));

test("initialized unmounted storage shows hardware details without claiming filesystem readiness", () => withDocument(el => {
  const state = snapshot();
  state.filesystem_format = "unknown";
  state.memory = { ...state.memory, capacity_bytes: 64 * 1024 ** 3, bus_clock_hz: 25000000,
    manufacturer: { id: 3, product_name: "SD64G", product_revision: "1.0",
      manufacture_year: 2026, manufacture_month: 11, serial_number: 0x12345678 } };
  renderServerStatus(state);
  assert.equal(el("#memory-state").textContent, "Not mounted");
  assert.match(el("#memory-note").textContent, /initialized but filesystem not mounted/);
  assert.equal(el("#memory-filesystem").textContent, "Unknown");
  assert.equal(el("#memory-speed").textContent, "25 MHz");
  assert.match(el("#memory-product").textContent, /SD64G/);
  assert.equal(el("#memory-serial").textContent, "12345678");
}));

test("SPI boards show four bus signals and retain card detection", () => withDocument(el => {
  const state = snapshot();
  renderServerStatus(state);
  state.hardware.capabilities = 0x8e;
  state.settings.storage_gpios = [12, 11, 13, 10, 255, 255];
  state.settings.card_detect_gpio = 8;
  renderServerStatus({ ...state, settings_supported: true, board_configuration: state.settings });
  assert.equal(el("#product-name").textContent, "ZephyrForge (SPI)");
  assert.equal(el("#board-storage-title").textContent, "Storage (SPI)");
  assert.deepEqual(el("#board-storage-pins").children.map(row => row.children.map(cell => cell.textContent)),
    [["SCK", "MOSI", "MISO", "CS", "Card detect"], ["GPIO12", "GPIO11", "GPIO13", "GPIO10", "GPIO8"]]);
}));

test("Pico W identifies a no-storage build and shows LED control only when advertised", () => withDocument(el => {
  const state = snapshot();
  state.hardware = { ...state.hardware, board_model: 3, mcu: "RP2040", capabilities: 0x86 };
  renderServerStatus(state);
  assert.equal(el("#product-name").textContent, "ZephyrForge (No storage)");
  assert.equal(el("#led-control").hidden, true);
  state.hardware.capabilities |= 1;
  state.runtime = { led_available: true, led_colour: 0 };
  renderServerStatus(state);
  assert.equal(el("#led-control").hidden, false);
}));

test("STM32 settings decode multi-port pin assignments", () => withDocument(el => {
  const state = snapshot();
  state.hardware = { ...state.hardware, board_model: 7, mcu_id: 5, mcu: "STM32F411", capabilities: 0x8e };
  const configuration = { ...state.settings, system_clock_mhz: 0, monitor_uart_index: 2,
    monitor_uart_tx_gpio: 2, monitor_uart_rx_gpio: 3,
    storage_gpios: [5, 0x17, 0x2d, 0x70, 255, 255], card_detect_gpio: 0x71 };
  renderServerStatus({ ...state, settings_supported: true, board_configuration: configuration });
  assert.deepEqual(el("#board-uart").children.map(row => row.children.map(cell => cell.textContent)),
    [["TX", "RX"], ["PA2", "PA3"]]);
  assert.deepEqual(el("#board-storage-pins").children.map(row => row.children.map(cell => cell.textContent)),
    [["SCK", "MOSI", "MISO", "CS", "Card detect"], ["PA5", "PB7", "PC13", "PH0", "PH1"]]);
}));

test("presentation uses the supplied operation projection consistently without reconstructing admission", () =>
  withDocument(el => {
    const state = snapshot();
    const operations = { ...operationState(state), canReboot: false,
      canSaveSettings: false, saveBlockReason: "Projected Save gate.", canRecover: false, recovery: "resync" };
    renderServerStatus({ ...state, settings_dirty: true }, operations);
    for (const id of ["reboot-control", "settings-save", "command-resync"]) assert.equal(el(`#${id}`).disabled, true);
    assert.equal(el("#settings-save").title, operations.saveBlockReason);
    assert.equal(el("#settings-note").textContent, operations.saveBlockReason);
    assert.equal(el("#command-resync").hidden, false);
  }));

test("unsupported hidden controls do not leave their blocker guidance visible", () => withDocument(el => {
  const state = snapshot();
  renderServerStatus(state);
  for (const id of ["#led-control", "#msc-controls",
    "#led-help", "#msc-help", "#benchmark-help"])
    assert.equal(el(id).hidden, true, `${id} should be hidden when its feature is unsupported`);
  assert.equal(el("#storage-open").disabled, true, "storage should not open an unavailable benchmark");
}));

test("missing-card guidance uses reported board wiring, not a fixed GPIO", () => withDocument(el => {
  for (const gpio of [3, 9, 255, undefined]) {
    renderServerStatus({ ...snapshot(), board_configuration: { ...snapshot().settings, card_detect_gpio: gpio },
      memory: { configured: true, sample_valid: true, presence_known: true, present: false } });
    const note = el("#memory-note").textContent;
    if (gpio !== undefined && gpio !== 255) assert.match(note, new RegExp(`GPIO${gpio}\\b`));
    else assert.doesNotMatch(note, /GPIO\d/);
  }
}));

test("server dashboard shows live Wi-Fi and Bluetooth state without treating unavailable reports as disabled", () => withDocument(el => {
  for (const render of [renderServerStatus]) {
    const state = { ...snapshot(), hardware: { ...snapshot().hardware, capabilities: 128,
      serial_number: "50787D173E8C0000" } };
    for (const [wireless, expected] of [
      [{ wifi_enabled: false, ssid: "saved", wifi_state: "connected" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "", wifi_state: "failed" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connected", ipv4: "192.168.1.9" }, "HomeDev (192.168.1.9)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connecting" }, "HomeDev (connecting)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "failed" }, "HomeDev (disconnected)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "disabled" }, "HomeDev (disconnected)"],
      [{ wifi_enabled: true, ssid: "<script>", wifi_state: "connected", ipv4: "10.0.0.2" }, "<script> (10.0.0.2)"],
      [null, "--"],
    ]) {
      render({ ...state, wireless });
      assert.equal(el("#wifi-state").textContent, expected);
      assert.equal(el("#wifi-diagnostics").hidden, false);
    }
    for (const [wireless, expected] of [
      [{ ble_enabled: false, ble_key_configured: true, ble_state: "advertising" }, "Disabled"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "off" }, "Off"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "off" }, "Off"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "advertising" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "connected" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "connected" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "advertising" }, "ZF-73E8C"],
      [null, "--"],
    ]) {
      render({ ...state, wireless });
      assert.equal(el("#ble-state").textContent, expected);
      assert.equal(el("#ble-diagnostics").hidden, false);
    }
    render({ ...state, hardware: { capabilities: 128 },
      wireless: { ble_enabled: true, ble_state: "connected" } });
    assert.equal(el("#ble-state").textContent, "--");
    render({ ...state, wireless_error: "Wi-Fi status read failed: disconnected" });
    assert.equal(el("#ble-state").textContent, "Unavailable");
    assert.equal(el("#wifi-state").textContent, "Unavailable");
    assert.match(el("#wifi-state").title, /read failed/);
    render({ ...state, connected: false });
    assert.equal(el("#wifi-state").textContent, "--");
    render({ ...state, hardware: { capabilities: 0x0e } });
    assert.equal(el("#wifi-diagnostics").hidden, true);
    assert.equal(el("#ble-diagnostics").hidden, true);
  }
}));

test("Bluetooth diagnostics show the expected ESP32-S3 default name without claiming it was reported", () => withDocument(el => {
  const state = { ...snapshot(), hardware: { ...snapshot().hardware, serial_number: "50787D173E8C0000" },
    wireless: { ble_enabled: true, ble_state: "advertising" } };
  renderServerStatus(state);
  assert.equal(el("#ble-state").textContent, "ZF-73E8C");
  assert.match(el("#ble-state").title, /actual name is not reported/);
  assert.match(el("#ble-state").ariaLabel, /actual name is not reported/);
  for (const [change, expected] of [
    [{ connected: false }, "--"], [{ wireless_error: "Unavailable" }, "Unavailable"],
    [{ wireless: { ble_enabled: false, ble_state: "advertising" } }, "Disabled"],
    [{ wireless: { ble_enabled: true, ble_state: "off" } }, "Off"],
    [{ hardware: { ...state.hardware, serial_number: "50787D173E8C0001" } }, "--"],
    [{ hardware: { ...state.hardware, serial_number: "invalid" } }, "--"],
    [{ hardware: { ...state.hardware, board_model: 3 } }, "--"],
  ]) {
    renderServerStatus({ ...state, ...change });
    assert.equal(el("#ble-state").textContent, expected);
    assert.equal(el("#ble-state").ariaLabel, null);
  }
}));

test("server dashboard retains storage visibility through stale reports without claiming readiness", () =>
  withDocument(el => {
    for (const render of [renderServerStatus]) {
      render({ connected: false });
      const state = snapshot();
      state.memory.present = false;
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true);
      state.memory = null;
      state.msc = null;
      state.storage_stale = true;
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true, "A missing report must not reveal absent storage");
      state.memory = { sample_valid: true, presence_known: true, present: true, initialized: true, configured: true };
      state.storage_stale = false;

      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, false, "Confirmed card insertion must update layout");
      state.memory = null;
      state.storage_stale = true;

      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, false);
      assert.equal(el("#memory-size").textContent, "--", "Stale readings must not be presented as live");

      render({ connected: false });
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true, "Disconnect must clear confirmed presence");
    }
  }));

test("card details survive stale benchmark admission without enabling storage operations", () => withDocument(el => {
  renderServerStatus({ connected: false });
  const state = snapshot();
  state.hardware.capabilities |= 32 | 64;
  state.board_configuration = { board_flags: 64 };
  state.self_test_stale = false;
  state.self_test = { active: false, state: "idle" };
  state.memory = { ...state.memory, bus_clock_hz: 40000000, capacity_bytes: 64 * 1024 ** 3,
    manufacturer: { id: 3, product_name: "SD64G", product_revision: "1.0",
      manufacture_year: 2026, manufacture_month: 11, serial_number: 0x12345678 } };
  renderServerStatus(state);
  assert.equal(el("#benchmark-start").disabled, false);
  assert.equal(el("#benchmark-help").hidden, true);
  assert.equal(el("#msc-toggle").disabled, false);
  const ids = ["#memory-speed", "#memory-size", "#memory-filesystem",
    "#memory-manufacturer", "#memory-product", "#memory-serial"];
  const details = ids.map(id => el(id).textContent);
  const stale = { ...state, storage_stale: true, memory: null, msc: null, filesystem_format: null };
  renderServerStatus(stale);
  assert.deepEqual(ids.map(id => el(id).textContent), details);
  assert.notEqual(el("#memory-state").textContent, "Ready");
  assert.match(el("#memory-note").textContent, /last-known.*fresh storage status/);
  assert.equal(el("#benchmark-start").disabled, true);
  assert.match(el("#benchmark-help").textContent, /fresh storage status/);
  assert.equal(el("#msc-toggle").disabled, true);
  const busy = { ...state, memory: { configured: true, sample_valid: false },
    self_test: { active: true, state: "writing" } };
  renderServerStatus(busy);
  assert.deepEqual(ids.map(id => el(id).textContent), details);
  assert.equal(el("#memory-state").textContent, "Busy (benchmarking)");
  assert.equal(el("#benchmark-start").disabled, true);
  assert.match(el("#benchmark-help").textContent, /already running/);
  assert.equal(el("#msc-toggle").disabled, true);
  const blockedCancel = { ...operationState(busy), canCancelBenchmark: false,
    benchmarkCancelBlockReason: "Finish recovery before canceling." };
  renderServerStatus(busy, blockedCancel);
  assert.equal(el("#benchmark-cancel").disabled, true);
  assert.equal(el("#benchmark-help").textContent, "Finish recovery before canceling.");
  for (const invalidation of [
    { connected: false },
    { ...state, memory: { configured: true, sample_valid: true, presence_known: true, present: false } },
    { ...state, memory: { configured: true, sample_valid: true, present: true, initialized: false } },
  ]) {
    renderServerStatus(state);
    renderServerStatus(invalidation);
    renderServerStatus(busy);
    assert.equal(el("#memory-size").textContent, "--");
    assert.equal(el("#memory-product").textContent, "--");
  }
  renderServerStatus({ ...state, memory: { ...state.memory, capacity_bytes: 2 * 1024 ** 3,
    manufacturer: { ...state.memory.manufacturer, product_name: "NEWSD" } } });
  assert.equal(el("#memory-size").textContent, "2.00 GiB");
  assert.match(el("#memory-product").textContent, /NEWSD/);
}));

test("USB drive button follows confirmed ownership and disables for stale or changing status", () => withDocument(el => {
  const state = snapshot();
  state.hardware.capabilities |= 64;
  state.storage_stale = false;
  renderServerStatus(state);
  assert.equal(el("#msc-toggle").textContent, "Enable USB drive");
  assert.equal(el("#msc-toggle").disabled, false);
  assert.equal(el("#msc-help").hidden, true);

  state.msc = { enabled: true, transition_pending: false };
  state.memory = { ...state.memory, initialized: false, sample_valid: false };
  renderServerStatus(state);
  assert.equal(el("#msc-toggle").textContent, "Return to firmware");
  assert.equal(el("#msc-toggle").disabled, false);
  assert.equal(el("#msc-help").hidden, true);

  for (const changes of [
    { storage_stale: true },
    { msc: { enabled: true, transition_pending: true } },
    { msc: null },
  ]) {
    renderServerStatus({ ...state, ...changes });
    assert.equal(el("#msc-toggle").textContent, "USB drive");
    assert.equal(el("#msc-toggle").disabled, true);
    assert.equal(el("#msc-help").hidden, false);
  }
}));

test("benchmark displays fresh progress, cumulative rates, terminal results and unavailable data", () => withDocument(el => {
  const state = snapshot();
  state.self_test_stale = false;
  state.self_test = { active: true, state: "writing", target_bytes: 32 * 1024 ** 2,
    written_bytes: 16 * 1024 ** 2, read_bytes: 0, progress_percent: 25,
    write_bytes_per_second: 2 * 1024 ** 2, read_bytes_per_second: null, mismatch_count: 0 };
  renderServerStatus(state);
  assert.equal(el("#benchmark-state").textContent, "Writing");
  assert.equal(el("#benchmark-progress").value, 25);
  assert.equal(el("#benchmark-percent").textContent, "25.0%");
  assert.equal(el("#benchmark-write").textContent, "2.00 MiB/s");
  assert.equal(el("#benchmark-read").textContent, "--");
  assert.equal(el("#benchmark-written").textContent, "16.0 / 32.0 MiB");
  assert.equal(el("#benchmark-result").textContent, "Test in progress");

  state.self_test = { ...state.self_test, state: "reading", written_bytes: 32 * 1024 ** 2,
    read_bytes: 16 * 1024 ** 2, progress_percent: 75, read_bytes_per_second: 1024 ** 2 };
  renderServerStatus(state);
  assert.equal(el("#benchmark-state").textContent, "Reading and verifying");
  assert.equal(el("#benchmark-progress").value, 75);
  assert.equal(el("#benchmark-read").textContent, "1.00 MiB/s");
  assert.equal(el("#benchmark-read-bytes").textContent, "16.0 / 32.0 MiB");

  renderServerStatus({ ...state, self_test: { ...state.self_test, progress_percent: 99.99 } });
  assert.equal(el("#benchmark-percent").textContent, "99.9%");
  state.self_test = { ...state.self_test, active: false, state: "passed", progress_percent: 100,
    read_bytes: 32 * 1024 ** 2 };
  renderServerStatus(state);
  assert.equal(el("#benchmark-state").textContent, "Completed");
  assert.equal(el("#benchmark-progress").value, 100);
  assert.equal(el("#benchmark-result").textContent, "0 mismatched bytes");

  state.self_test = { ...state.self_test, state: "failed", error: 3, filesystem_result: 4, file_remains: true };
  renderServerStatus(state);
  assert.equal(el("#benchmark-state").textContent, "Failed");
  assert.equal(el("#benchmark-result").textContent, "Error 3; filesystem 4; EFTEST.BIN may remain");

  for (const unavailable of [
    { ...state, self_test_stale: true },
    { ...state, self_test: null },
    { ...state, connected: false },
  ]) {
    renderServerStatus(unavailable);
    assert.equal(el("#benchmark-state").textContent, "Waiting for fresh status");
    assert.equal(el("#benchmark-progress").value, undefined);
    assert.equal(el("#benchmark-percent").textContent, "--");
    assert.equal(el("#benchmark-write").textContent, "--");
    assert.equal(el("#benchmark-read-bytes").textContent, "--");
    assert.equal(el("#benchmark-result").textContent, "Waiting for fresh status");
  }
  renderServerStatus({ ...state, self_test: { active: false, state: "idle", target_bytes: 0, progress_percent: 0 } });
  assert.equal(el("#benchmark-state").textContent, "Ready");
  assert.equal(el("#benchmark-progress").value, undefined);
  assert.equal(el("#benchmark-result").textContent, "No result yet");
  renderServerStatus({ ...state, self_test: { active: true, state: "writing", target_bytes: 1024,
    progress_percent: 101, write_bytes_per_second: -1, written_bytes: 1025 } });
  assert.equal(el("#benchmark-progress").value, undefined);
  assert.equal(el("#benchmark-write").textContent, "--");
  assert.equal(el("#benchmark-written").textContent, "--");
  renderServerStatus({ ...state, self_test: { active: false, state: "failed" } });
  assert.equal(el("#benchmark-result").textContent, "Failed; error details unavailable");
  renderServerStatus({ ...state, self_test: { active: false, state: "__proto__" } });
  assert.equal(el("#benchmark-state").textContent, "Unknown state");
}));

test("storage stays hidden until detected but keeps detected initialization failures visible", () => withDocument(el => {
  const section = el('[aria-labelledby="memory-title"]');
  renderServerStatus({ connected: false });
  assert.equal(section.hidden, true);
  const state = snapshot();
  state.memory = { configured: true, sample_valid: true, initialized: false, presence_known: false, present: null };
  renderServerStatus(state);
  assert.equal(section.hidden, true);
  state.memory = { ...state.memory, presence_known: true, present: true };
  renderServerStatus(state);
  assert.equal(section.hidden, false);
  assert.match(el("#memory-note").textContent, /not initialized/);
  renderServerStatus({ ...state, memory: { configured: true, sample_valid: false } });
  assert.equal(section.hidden, false);
  renderServerStatus({ ...state, memory: null, storage_stale: true });
  assert.equal(section.hidden, false);
  state.memory = { ...state.memory, presence_known: false, present: null };
  renderServerStatus(state);
  assert.equal(section.hidden, true);
  state.memory.initialized = true;
  renderServerStatus(state);
  assert.equal(section.hidden, false, "Successful initialization establishes card detection");
}));

test("status normalization reads only the shared nested shape", () => {
  const msc = { enabled: true, transition_pending: false };
  const status = normalizeStatus({ settings_supported: true, memory: { msc, filesystem_format: "fat32" },
    board_configuration: { system_clock_mhz: 240, sdcard_profile: 0, radios: 3, tcp_cli_enabled: false, led_gpio: 255 } });
  assert.deepEqual(status.msc, msc);
  assert.equal(status.filesystem_format, "fat32");
  assert.deepEqual(status.settings, { system_clock_mhz: 240, sdcard_profile: 0, radios: 3, tcp_cli_enabled: false });
  const stale = normalizeStatus({ settings_supported: false, memory: null, board_configuration: null });
  assert.equal(stale.msc, null);
  assert.equal(stale.filesystem_format, null);
  assert.equal(stale.settings, null);
});

test("diagnostic rendering distinguishes missing facts, explicit false and reported unassigned sentinels", () =>
  withDocument(el => {
    for (const cdc_open of [undefined, "bad", false, true]) {
      // ZephyrForge has no CDC console, so even a reported CDC state is never displayed.
      const result = statusResponse({
        connected: true, reboot_pending: false, command_outcome_uncertain: false, settings_supported: true,
        telemetry_stale: false, storage_stale: false, self_test_stale: false,
        hardware: { capabilities: 2, product_name: {} },
        runtime: { cdc_open },
        memory: { msc: { enabled: false, transition_pending: false } },
        board_configuration: { system_clock_mhz: 160, sdcard_profile: 0, radios: 0,
          monitor_uart_index: "bad", monitor_uart_tx_gpio: "bad", monitor_uart_rx_gpio: 255,
          storage_gpios: [0, 255], reset_cause: "bad" },
      });
      renderServerStatus(normalizeStatus(result));
      assert.equal(el("#cdc-state").textContent, "");
      assert.equal(el("#board-uart-title").textContent, "Monitor UART");
      assert.equal(el("#board-uart").children[1].children[0].textContent, "--");
      assert.equal(el("#board-uart").children[1].children[1].textContent, "Unassigned");
      assert.deepEqual(el("#board-storage-pins").children[1].children.map(cell => cell.textContent),
        ["GPIO0", "Unassigned", "--", "--", "--", "--", "--"]);
      assert.equal(el("#board-reset-cause").textContent, "--");
      assert.equal(el("#product-name").textContent, "--");
      assert.equal(el("#board-model").textContent, "--");
      assert.match(el("#status-message").textContent, /Unavailable diagnostic fields/);
    }
    for (const monitor_uart_index of [0, 1, 255]) {
      renderServerStatus({ ...snapshot(), board_configuration: { ...snapshot().settings, monitor_uart_index } });
      assert.equal(el("#board-uart-title").textContent,
        monitor_uart_index === 255 ? "Monitor UART" : `Monitor UART${monitor_uart_index}`);
    }
    renderServerStatus({ ...snapshot(), hardware: { ...snapshot().hardware, board_model: 9 },
      board_configuration: { ...snapshot().settings, reset_cause: 0 } });
    assert.equal(el("#board-model").textContent, "Unknown (9)");
    assert.equal(el("#board-mcu").textContent, "ESP32-S3");
    assert.equal(el("#board-reset-cause").textContent, "Unknown");
    renderServerStatus({ ...snapshot(), hardware: { ...snapshot().hardware, board_model: 5, mcu: "RP2350" } });
    assert.equal(el("#board-model").textContent, "Raspberry Pi Pico 2 W");
    renderServerStatus({ ...snapshot(), board_configuration: { ...snapshot().settings, reset_cause: 1 } });
    assert.equal(el("#board-model").textContent, "ESP32-S3-DevKitC-1");
    assert.equal(el("#board-mcu").textContent, "ESP32-S3");
    assert.equal(el("#board-reset-cause").textContent, "Power-on");
    assert.equal(el("#product-name").textContent, "ZephyrForge (SDMMC)");
    assert.equal(el("#board-storage-title").textContent, "Storage (SDMMC)");
    assert.deepEqual(el("#board-storage-pins").children[0].children.map(cell => cell.textContent),
      ["CLK", "CMD", "DAT0", "DAT1", "DAT2", "DAT3", "Card detect"]);
    assert.deepEqual(el("#board-storage-pins").children[1].children.map(cell => cell.textContent),
      ["GPIO12", "GPIO11", "GPIO13", "GPIO14", "GPIO15", "GPIO10", "Unassigned"]);
    assert.deepEqual(el("#board-uart").children[1].children.map(cell => cell.textContent), ["GPIO43", "GPIO44"]);
  }));

test("inactive-core and unmounted-card diagnostics do not turn live telemetry into a warning", () => withDocument(el => {
  const status = statusResponse({ connected: true, command_outcome_uncertain: false, reboot_pending: false,
    settings_supported: true, telemetry_stale: false, storage_stale: false, self_test_stale: true,
    hardware: { capabilities: 2 }, runtime: { cpu_usage_core0_basis_points: 0, cpu_usage_core1_basis_points: null,
      temperature_valid: false, temperature_centidegrees: null },
    memory: { configured: true, sample_valid: true, initialized: false, presence_known: false, present: null,
      bus_clock_hz: null, capacity_bytes: null, msc: { enabled: false, transition_pending: false } },
    board_configuration: { system_clock_mhz: 240, sdcard_profile: 0, radios: 0 } });
  renderServerStatus(normalizeStatus(status));
  assert.equal(el(".status-line").dataset.error, "false");
  assert.equal(el("#status-message").textContent, "HID telemetry is live");
  assert.equal(el("#cpu-usage-core0").textContent, "0.0% / --");
  assert.equal(el("#temperature").textContent, "--");
  assert.equal(el("#memory-size").textContent, "--");
  assert.match(el("#memory-note").textContent, /not mounted/i);
}));

test("service load shows both cores and discards readings when telemetry becomes stale", () => withDocument(el => {
  for (const [core0, core1, expected] of [
    [310, null, "3.1% / --"], [0, null, "0.0% / --"], [null, 1234, "-- / 12.3%"],
    [310, 0, "3.1% / 0.0%"], [null, null, "-- / --"], [undefined, undefined, "-- / --"],
  ]) {
    renderServerStatus({ ...snapshot(),
      runtime: { cpu_usage_core0_basis_points: core0, cpu_usage_core1_basis_points: core1 } });
    assert.equal(el("#cpu-usage-core0").textContent, expected);
  }
  renderServerStatus({ ...snapshot(), telemetry_stale: true,
    runtime: { cpu_usage_core0_basis_points: 310, cpu_usage_core1_basis_points: 0 } });
  assert.equal(el("#cpu-usage-core0").textContent, "-- / --");
}));

test("partial manufacturer diagnostics remain renderable and diagnostic warnings do not hide behind settings notes",
  () => withDocument(el => {
    for (const manufacturer of [{}, { id: 3 }, { serial_number: 0 }, { product_name: "Card" }]) {
      renderServerStatus({ ...snapshot(), diagnostic_error: "Unavailable diagnostic fields: memory.manufacturer.",
        memory: { ...snapshot().memory, manufacturer } });
      assert.equal(el("#memory-product").textContent, "--");
      assert.equal(el("#memory-serial").textContent, manufacturer.serial_number === 0 ? "00000000" : "--");
      assert.match(el("#status-message").textContent, /Unavailable diagnostic/);
      assert.equal(el("#status-message").hidden, false);
    }
  }));
