// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { renderStatus } from "../../../src/js/dashboard/view.mjs";
import { appFixture, enableWifi } from "../../support/app-fixture.mjs";

test("server dashboard presents expected USB reconnection without hiding real errors", () => {
  const saved = globalThis.document;
  const elements = new Map();
  const element = selector => {
    if (!elements.has(selector)) elements.set(selector, {
      dataset: {}, valueAsNumber: 32, setAttribute() {}, removeAttribute() {}, replaceChildren() {},
    });
    return elements.get(selector);
  };
  globalThis.document = { querySelector: element, createElement: () => ({ append() {} }) };
  try {
    renderStatus({ connected: false, reconnecting: true });
    assert.equal(element("#connection-label").textContent, "Reconnecting");
    assert.equal(element("#status-message").textContent, "Reconnecting...");
    assert.equal(element(".status-line").dataset.error, "false");
    assert.equal(element("#settings-note").textContent, "Waiting for a ZephyrForge connection.");
    assert.equal(element("#status-message").hidden, true);
    renderStatus({ connected: false, reconnecting: true, error: "read error" });
    assert.equal(element("#connection-label").textContent, "Reconnecting");
    assert.equal(element("#status-message").textContent, "read error");
    assert.equal(element(".status-line").dataset.error, "true");
    assert.equal(element("#status-message").hidden, false);
    const stale = { connected: true, settings_supported: true, storage_stale: true,
      hardware: { capabilities: 128 | 16 | 4 },
      wireless: { ssid: "saved", wifi_enabled: true, ble_enabled: false,
        ble_key_configured: false, tcp_cli_enabled: false },
      settings: { system_clock_mhz: 240, sdcard_profile: 0, radios: 1 },
      wireless_dirty: true, wireless_stage_valid: true, msc: { enabled: false, transition_pending: false } };
    renderStatus(stale);
    assert.equal(element("#settings-save").disabled, true);
    assert.equal(element("#settings-note").textContent, "Waiting for fresh storage status.");
    assert.equal(element("#settings-save").title, element("#settings-note").textContent);
    renderStatus({ ...stale, storage_stale: false });
    assert.equal(element("#settings-save").disabled, false);
    assert.equal(element("#settings-save").title, "");
  } finally {
    globalThis.document = saved;
  }
});

test("saved Wi-Fi remains visible while storage is unavailable or absent", async context => {
  const { state, connected, elements } = await appFixture(context);
  connected.hardware.capabilities = 0x96;
  connected.settings.radios = 1;
  connected.storage_stale = true;
  connected.memory = null;
  connected.msc = null;
  await state.tick();
  assert.equal(elements.get("#settings-wifi").checked, true);
  assert.equal(elements.get("#settings-wifi").disabled, true, "storage-capable boards still require fresh status");
  assert.equal(elements.get("#settings-note").textContent, "Waiting for fresh storage status.");

  connected.hardware.capabilities = 0x86;
  await state.tick();
  assert.equal(elements.get("#settings-wifi").checked, true);
  assert.equal(elements.get("#settings-wifi").disabled, false);
  assert.equal(elements.get("#settings-note").textContent, "");
  assert.equal(elements.get("#reboot-control").disabled, false);
});

test("startup polling and drafts recover after status and scan failures", async context => {
  const { state, connected, handlers, elements, requestedUrls } = await appFixture(context);
  connected.hardware.capabilities |= 128;
  await state.tick();
  assert.equal(typeof handlers.get("#reboot-control:click"), "function");
  assert.equal(typeof state.tick, "function", "startup must register status polling");
  assert.equal(elements.get("#connection-label").textContent, "Connected",
    elements.get("#status-message").textContent);
  assert.equal(elements.get("#settings-note").textContent, "");
  assert.equal(elements.get("#settings-note").hidden, true);
  const statusRequests = () => requestedUrls.filter(url => url.startsWith("/api/status?")).length;
  const visibleStatusRequests = statusRequests();
  globalThis.document.hidden = true;
  state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(statusRequests(), visibleStatusRequests, "background tabs pause status polling");
  globalThis.document.hidden = false;
  handlers.get("document:visibilitychange")();
  await new Promise(resolve => setImmediate(resolve));
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(statusRequests(), visibleStatusRequests + 1, "returning to the tab refreshes status immediately");
  elements.get("#settings-ble").checked = true;
  handlers.get("#settings-ble:change")();
  state.statusFails = true;
  await state.tick();
  assert.equal(elements.get("#settings-ble").checked, true, "a transient status error preserves settings drafts");
  assert.equal(elements.get("#settings-ble").disabled, true, "commands stay disabled while status is stale");
  assert.match(elements.get("#status-message").textContent, /Status unavailable/);
  assert.equal(elements.get("#status-freshness").hidden, false);
  assert.match(elements.get("#status-freshness").textContent, /Last successful status fetch/);
  state.statusFails = false;
  await state.tick();
  assert.equal(elements.get("#settings-ble").checked, true);
  assert.equal(elements.get("#status-freshness").hidden, true);
  const scansBefore = requestedUrls.filter(url => url === "/api/boards").length;
  state.statusUnknownBoard = true;
  await state.tick();
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(requestedUrls.filter(url => url === "/api/boards").length, scansBefore + 1,
    "a restarted server's unknown-board reply triggers one rate-limited rescan");
  state.statusUnknownBoard = false;
  await state.tick();
  assert.equal(elements.get("#board-select").value, "board-a", "the rescan keeps the selected board");
  state.boardScanFails = true;
  await handlers.get("#rescan-boards:click")();
  assert.equal(elements.get("#settings-ble").checked, true,
    "a failed rescan preserves the selected board and drafts");
  assert.match(elements.get("#status-message").textContent, /Board scan failed/);
  state.boardScanFails = false;
  await state.tick();
});

test("board identity warnings stay visible across status polls and clear on a clean rescan", async context => {
  const { state, handlers, elements } = await appFixture(context);
  state.boardWarnings = ["Duplicate ZephyrForge board identity; disconnect boards with duplicate serials"];
  await handlers.get("#rescan-boards:click")();
  assert.match(elements.get("#status-message").textContent, /Duplicate ZephyrForge/);
  await state.tick();
  assert.match(elements.get("#status-message").textContent, /Duplicate ZephyrForge/);
  state.boardWarnings = [];
  await handlers.get("#rescan-boards:click")();
  assert.doesNotMatch(elements.get("#status-message").textContent, /Duplicate ZephyrForge/);
});

test("board selector uses short IDs across boards without losing identity or collision safety", async context => {
  const { state, handlers, elements } = await appFixture(context);
  const boards = [
    { id: "board-a", serial_number: "50787d173e8c0000", device_path: "/hid/a" },
    { id: "board-b", serial_number: null, device_path: "/hid/b" },
    { id: "board-d", serial_number: "1122334455667788", device_path: "/hid/d" },
  ];
  state.responses.set("/api/boards", () => ({ ok: true, json: async () => ({ boards }) }));
  await handlers.get("#rescan-boards:click")();
  const option = id => elements.get("#board-select").children.find(item => item.value === id);
  assert.equal(option("board-a").textContent, "ZF-73E8C");
  assert.equal(option("board-a").title, "ZephyrForge / 50787d173e8c0000");
  assert.equal(option("board-b").textContent, "ZephyrForge / HID /hid/b");
  assert.equal(option("board-d").textContent, "ZF-45566");
  assert.equal(option("board-d").title, "ZephyrForge / 1122334455667788");
  await handlers.get("#reboot-control:click")();
  assert.match(elements.get("#reboot-board-target").textContent, /50787d173e8c0000/);
  handlers.get("#cancel-reboot:click")();

  boards.push({ id: "board-c", serial_number: "111111173E8C0000", device_path: "/hid/c" });
  boards.push({ id: "board-e", serial_number: "1111111455660000", device_path: "/hid/e" });
  await handlers.get("#rescan-boards:click")();
  assert.equal(option("board-a").textContent, "ZF-73E8C / 50787d173e8c0000 / HID /hid/a");
  assert.equal(option("board-c").textContent, "ZF-73E8C / 111111173E8C0000 / HID /hid/c");
  assert.equal(option("board-d").textContent, "ZF-45566 / 1122334455667788 / HID /hid/d");
  assert.equal(option("board-e").textContent, "ZF-45566 / 1111111455660000 / HID /hid/e");
  assert.equal(elements.get("#board-select").value, "board-a");
});

test("settings presentation waits for fresh storage status", async context => {
  const { connected, elements } = await appFixture(context);
  for (const storageState of [{ storage_stale: true }, { msc: null }]) {
    renderStatus({ ...connected, ...storageState });
    assert.equal(elements.get("#settings-note").textContent, "Waiting for fresh storage status.");
    assert.equal(elements.get("#settings-note").hidden, false);
    for (const selector of ["#settings-save", "#reboot-control"]) {
      assert.equal(elements.get(selector).disabled, true);
    }
    renderStatus({ ...connected, ...storageState, settings_dirty: true });
    assert.equal(elements.get("#settings-save").disabled, true);
    assert.equal(elements.get("#settings-note").textContent, "Waiting for fresh storage status.");
    renderStatus({ ...connected, ...storageState, settings_message: "Save failed: device busy" });
    assert.equal(elements.get("#settings-note").textContent, "Save failed: device busy");
    assert.equal(elements.get("#settings-note").hidden, false);
  }
  renderStatus(connected);
  assert.equal(elements.get("#product-name").textContent, "ZephyrForge (SDMMC)");
  assert.equal(Boolean(elements.get("#reboot-control").disabled), false);
  renderStatus({ ...connected, hardware: { ...connected.hardware, capabilities: 4 | 16 } });
  assert.equal(elements.get("#reboot-control").disabled, true, "reboot requires capability bit 1");
  renderStatus({ ...connected, hardware: { ...connected.hardware, capabilities: 2 | 16 }, settings_dirty: true });
  assert.equal(elements.get("#settings-save").disabled, true, "saving requires capability bit 2");
  assert.equal(elements.get("#settings-save").title, "Firmware does not support saving boot settings.");
  renderStatus({ ...connected, settings_dirty: true });
  assert.equal(elements.get("#settings-save").disabled, false);
  assert.equal(elements.get("#settings-note").textContent, "");
  assert.equal(elements.get("#settings-note").hidden, true);
});

test("host-owned uncertain commands explain the write gate without changing connection health", async context => {
  const { connected, state, elements } = await appFixture(context);
  connected.command_outcome_uncertain = true;
  connected.command_resync_supported = true;
  await state.tick();
  assert.equal(elements.get("#connection-label").textContent, "Connected");
  assert.match(elements.get("#status-message").textContent, /previous command outcome is uncertain.*Re-sync/i);
  assert.equal(elements.get(".status-line").dataset.error, "true");
  assert.equal(elements.get("#settings-save").disabled, true);
  assert.equal(elements.get("#reboot-control").disabled, true);
  assert.equal(elements.get("#command-resync").hidden, false);
  assert.equal(elements.get("#command-resync").disabled, false);
});

test("clock selection is absent and storage stays on the Standard profile", async context => {
  const { connected, elements, saveAndConfirm, savedSettings, state } = await appFixture(context);
  const html = readFileSync(new URL("../../../src/index.html", import.meta.url), "utf8");
  assert.doesNotMatch(html, /id="settings-clock"/);
  assert.doesNotMatch(html, /id="settings-storage"|High-Speed|id="settings-tcp-cli"/);
  connected.settings.sdcard_profile = 1;
  await state.tick();
  assert.equal(elements.get("#settings-save").disabled, false, "a non-Standard saved profile is repaired by Save");
  await saveAndConfirm();
  assert.deepEqual(savedSettings.at(-1), { system_clock_mhz: 240, sdcard_profile: 0, radios: 0 });
});

test("storage telemetry, pin rows, and dashboard layout preserve presentation", async context => {
  const { connected, elements } = await appFixture(context);
  connected.memory = { mode: "sdmmc" };
  delete connected.filesystem_format;
  renderStatus({ ...connected, memory: { configured: true, sample_valid: false, initialized: false } });
  assert.equal(elements.get("#memory-state").textContent, "Busy");
  assert.equal(elements.get("#memory-note").textContent, "");
  assert.equal(elements.get("#memory-speed").textContent, "--");
  for (const speedMode of ["standard", 1]) {
    renderStatus({ ...connected, memory: { configured: true, sample_valid: true, initialized: true,
      present: true, bus_clock_hz: 25000000, speed_mode: speedMode } });
    assert.equal(elements.get("#memory-state").textContent, "Not mounted");
    assert.equal(elements.get("#memory-speed").textContent, "25 MHz");
  }
  renderStatus({ ...connected, memory: { configured: true, sample_valid: true, initialized: false } });
  assert.equal(elements.get("#memory-state").textContent, "Not initialized");
  assert.equal(elements.get("#memory-note").textContent,
    "Card not mounted; check card insertion, UART logs and SD wiring.");
  const validStorage = { ...connected, filesystem_format: "exfat", memory: {
    configured: true, sample_valid: true, initialized: true, present: true, mode: "sdmmc",
    bus_clock_hz: 25000000, speed_mode: "standard", capacity_bytes: 127865454592,
    manufacturer: { id: 3, product_name: "SB128", product_revision: "8.0", manufacture_year: 2020,
      manufacture_month: 1, serial_number: 4089330880 },
  } };
  const busyStorage = { ...connected, memory: { configured: true, sample_valid: false } };
  renderStatus(validStorage);
  const detailIds = ["#memory-speed", "#memory-size", "#memory-filesystem",
    "#memory-manufacturer", "#memory-product", "#memory-serial"];
  const details = detailIds.map(id => elements.get(id).textContent);
  for (let sample = 0; sample < 3; sample++) {
    renderStatus(busyStorage);
    assert.equal(elements.get("#memory-state").textContent, "Busy");
    assert.equal(elements.get("#memory-note").textContent, "");
    assert.deepEqual(detailIds.map(id => elements.get(id).textContent), details);
  }
  for (const invalidation of [
    { connected: false },
    { ...connected, memory: { configured: true, sample_valid: true, presence_known: true, present: false } },
    { ...connected, memory: { configured: true, sample_valid: true, present: true, initialized: false } },
  ]) {
    renderStatus(validStorage);
    renderStatus(invalidation);
    renderStatus(busyStorage);
    assert.equal(elements.get("#memory-speed").textContent, "--", "invalidated details must not return");
  }
  renderStatus(connected);
  const rows = id => elements.get(id).children.map(row => row.children.map(cell => cell.textContent));
  renderStatus(connected);
  assert.equal(elements.get("#board-uart-title").textContent, "Monitor UART0");
  assert.equal(elements.get("#board-storage-title").textContent, "Storage (SDMMC)");
  assert.deepEqual(rows("#board-uart"), [["TX", "RX"], ["GPIO43", "GPIO44"]]);
  assert.deepEqual(rows("#board-storage-pins"),
    [["CLK", "CMD", "DAT0", "DAT1", "DAT2", "DAT3", "Card detect"],
      ["GPIO12", "GPIO11", "GPIO13", "GPIO14", "GPIO15", "GPIO10", "Unassigned"]]);
  assert.equal(elements.get("#board-reset-cause").textContent, "Power-on");
  const uartRows = elements.get("#board-uart").children;
  const storageRows = elements.get("#board-storage-pins").children;
  renderStatus({ ...connected, board_configuration: structuredClone(connected.board_configuration) });
  assert.strictEqual(elements.get("#board-uart").children, uartRows,
    "unchanged UART pin configuration keeps its rendered rows");
  assert.strictEqual(elements.get("#board-storage-pins").children, storageRows,
    "unchanged storage pin configuration keeps its rendered rows");
  for (const [cause, label] of [[0, "Unknown"], [2, "Watchdog"], [3, "Software request"], [4, "Unassigned (4)"]]) {
    renderStatus({ ...connected, board_configuration: { ...connected.board_configuration, reset_cause: cause } });
    assert.equal(elements.get("#board-reset-cause").textContent, label);
  }
  renderStatus(connected);
  assert.equal(elements.get("#board-model").textContent, "ESP32-S3-DevKitC-1");
  assert.equal(elements.get("#board-mcu").textContent, "ESP32-S3");
  assert.equal(elements.get("#ram-usage").textContent, "118.2 / 512 KiB (23.1%)");
  renderStatus({ ...connected, hardware: { ...connected.hardware, psram_total_bytes: 8 << 20,
    psram_reserved_bytes: 1 << 20, flash_total_bytes: 16 << 20 } });
  assert.equal(elements.get("#ram-usage").textContent, "118.2 / 512 KiB (23.1%)");
  assert.equal(elements.get("#psram-usage").textContent, "1.0 / 8.0 MiB (12.5%)");
  assert.equal(elements.get("#flash-capacity").textContent, "16.0 MiB");
  assert.equal(elements.get("#memory-capacity").textContent, "16 MiB flash · 8 MiB PSRAM");
  renderStatus({ ...connected, hardware: { ...connected.hardware, psram_total_bytes: null, flash_total_bytes: null } });
  assert.equal(elements.get("#psram-usage").textContent, "--");
  assert.equal(elements.get("#flash-capacity").textContent, "--");
  assert.equal(elements.get("#memory-capacity").textContent, "-- MiB flash · -- MiB PSRAM");
  renderStatus({ ...connected, hardware: { ...connected.hardware, board_model: 1, mcu: undefined } });
  assert.equal(elements.get("#board-model").textContent, "ESP32-S3-DevKitC-1");
  assert.equal(elements.get("#board-mcu").textContent, "--");
  renderStatus({ ...connected, runtime: { cpu_usage_core0_basis_points: 1234, cpu_usage_core1_basis_points: null } });
  assert.equal(elements.get("#cpu-usage-core0").textContent, "12.3% / --");
  const html = readFileSync(new URL("../../../src/index.html", import.meta.url), "utf8");
  const identity = html.split('aria-label="Hardware identity"')[1].split("</section>")[0];
  assert.deepEqual([...identity.matchAll(/<strong id="([^"]+)"/g)].map(match => match[1]),
    ["product-name", "serial", "identity-clock", "firmware-version", "memory-capacity"]);
  assert.match(identity, /<details[^>]*id="product-information"[\s\S]*?id="product-name"[\s\S]*?<dd id="board-model">/);
  const product = identity.split('id="product-information"')[1].split("</details>")[0];
  assert.deepEqual([...product.matchAll(/<dd id="([^"]+)"/g)].map(match => match[1]),
    ["board-model", "board-mcu"]);
  const clock = identity.split('id="system-clock-information"')[1].split("</details>")[0];
  assert.match(clock, /<summary>[\s\S]*?id="identity-clock"[\s\S]*?<dt>Reset cause<\/dt><dd id="board-reset-cause">/);
  assert.match(identity, /<details[^>]*id="module-memory"[\s\S]*?<summary>[\s\S]*?id="ram-usage"/);
  assert.doesNotMatch(html, /memory-inventory-title/);
  assert.doesNotMatch(html, /id="ram-reserved"|id="ram-total"/);
  assert.doesNotMatch(html, /id="mcu"|Microcontroller/);
  assert.match(html, />Save&amp;Reboot<\/button>/);
  assert.match(html, />Reboot Board<\/button>/);
  assert.match(html, /id="identity-title">\s*<button[^>]*id="settings-open"[^>]*>Device information/);
  assert.doesNotMatch(html, /Board configuration/);
  assert.doesNotMatch(html, /BOOT CONFIGURATION/);
  assert.doesNotMatch(html, /class="eyebrow"/);
  assert.doesNotMatch(html, /metric-product/);
  const diagnostics = html.split('<dl class="runtime-grid runtime-summary">')[1].split("</dl>")[0];
  assert.deepEqual([...diagnostics.matchAll(/<dt>([^<]+)<\/dt>/g)].map(match => match[1]),
    ["Uptime", "Service load (Core 0 / Core 1)", "Board temperature", "Wi-Fi", "Bluetooth"]);
  assert.doesNotMatch(diagnostics, /id="memory-speed"/);
  assert.doesNotMatch(html, /id="cpu-usage-core1"|id="cdc-state"|id="msc-control"|id="self-test/);
  assert.doesNotMatch(html, /\bPico\b|>PF</);
  const storage = html.split('aria-labelledby="memory-title"')[1].split("</section>")[0];
  assert.match(storage, /id="storage-open"[^>]*aria-controls="benchmark-dialog"/);
  assert.match(html, /<dialog[^>]*id="benchmark-dialog"/);
  assert.match(storage, /<dt>Bus speed<\/dt><dd id="memory-speed">/);
  assert.match(storage, /id="storage-manufacturer-information"[\s\S]*?<summary>[\s\S]*?Manufacturer/);
  assert.match(storage, /id="storage-manufacturer-information"[\s\S]*?<dt>Product<\/dt><dd id="memory-product">/);
  assert.match(storage, /<\/details><\/dt>\s*<dd id="memory-manufacturer">/);
  assert.doesNotMatch(html, /id="memory-mode"/);
  const pins = html.match(/<details class="pin-map-disclosure"([^>]*)>(\s*<summary>Pin configuration[\s\S]*?)<\/details>/);
  assert.ok(pins);
  assert.doesNotMatch(pins[1], /\bopen\b/);
  assert.match(pins[2], /<summary>Pin configuration<\/summary>/);
  assert.doesNotMatch(pins[2], /board-reset-cause/);
  assert.doesNotMatch(diagnostics, /board-reset-cause/);
  for (const id of ["board-uart", "board-storage-pins"]) {
    assert.ok(pins[2].includes(`id="${id}"`));
  }
});

test("USB drive button rechecks ownership before opening or confirming a handoff", async context => {
  const { connected, state, handlers, elements, requestedUrls } = await appFixture(context);
  connected.hardware.capabilities |= 64;
  connected.memory = { ...connected.memory, initialized: true, sample_valid: true };
  await state.tick();
  const toggle = elements.get("#msc-toggle");
  assert.equal(toggle.textContent, "Enable USB drive");
  await handlers.get("#msc-toggle:click")();
  assert.equal(elements.get("#msc-dialog").open, true);
  assert.equal(elements.get("#confirm-msc").textContent, "Enable USB drive");

  connected.msc = { enabled: true, transition_pending: false };
  await state.tick();
  await handlers.get("#confirm-msc:click")();
  assert.equal(requestedUrls.some(url => url.startsWith("/api/msc?")), false);
  assert.equal(toggle.textContent, "Return to firmware");
  await handlers.get("#msc-toggle:click")();
  assert.match(elements.get("#msc-warning").textContent, /Safely eject/);
  connected.msc.transition_pending = true;
  await state.tick();
  assert.equal(toggle.disabled, true);
  assert.equal(toggle.textContent, "USB drive");
  await handlers.get("#confirm-msc:click")();
  await handlers.get("#msc-toggle:click")();
  assert.equal(requestedUrls.some(url => url.startsWith("/api/msc?")), false);
  assert.equal(elements.get("#msc-dialog").open, false);
});

test("settings and reboot recovery preserve per-board command ownership", async context => {
  const {
    state, connected, handlers, elements, requestedUrls, wirelessSettings, saveAndConfirm, switchBoard,
    reconnect,
  } = await appFixture(context);
  connected.hardware.capabilities |= 128;
  await state.tick();
  assert.equal(elements.get("#board-select").value, "board-a");
  assert.equal(elements.get("#board-select").children.find(option => option.value === "board-a").textContent,
    "ZephyrForge / board-A");
  assert.equal(elements.get("#board-select").children.find(option => option.value === "board-b").textContent,
    "ZephyrForge / HID /hid/b");
  assert.ok(requestedUrls.includes("/api/status?board=board-a"));
  elements.get("#settings-ble").checked = true;
  await handlers.get("#settings-ble:change")();
  await handlers.get("#ble-generate:click")();
  const beforeCancel = requestedUrls.length;
  await handlers.get("#settings-save:click")();
  assert.equal(elements.get("#configuration-dialog").open, true);
  assert.match(elements.get("#configuration-dialog-wireless").textContent, /Bluetooth radio: Disabled to Enabled/);
  handlers.get("#cancel-configuration:click")();
  assert.equal(elements.get("#configuration-dialog").open, false);
  await handlers.get("#reboot-control:click")();
  assert.equal(elements.get("#reboot-dialog").open, true);
  assert.match(elements.get("#reboot-consequence").textContent, /Unsaved.*lost/);
  handlers.get("#cancel-reboot:click")();
  handlers.get("#reboot-control:click")();
  handlers.get("#reboot-dialog:keydown")({ key: "Escape", preventDefault() {} });
  assert.equal(elements.get("#reboot-dialog").open, false);
  await handlers.get("#confirm-reboot:click")();
  await handlers.get("#confirm-configuration:click")();
  assert.equal(requestedUrls.length, beforeCancel);
  await saveAndConfirm();
  assert.deepEqual(wirelessSettings[0].board, { system_clock_mhz: 240, sdcard_profile: 0, radios: 2 });
  assert.match(wirelessSettings[0].ble_key, /^[0-9a-f]{64}$/);
  assert.equal(requestedUrls.at(-1), "/api/wireless?board=board-a");
  assert.equal(requestedUrls.filter(url => url.startsWith("/api/reboot")).length, 0);
  await reconnect();
  elements.get("#settings-ble").checked = false;
  await handlers.get("#settings-ble:change")();
  await handlers.get("#settings-save:click")();
  assert.match(elements.get("#configuration-wireless-warning").textContent, /permanently erases/);
  await handlers.get("#confirm-configuration:click")();
  assert.deepEqual(wirelessSettings[1].board, { system_clock_mhz: 240, sdcard_profile: 0, radios: 0 });
  assert.equal(wirelessSettings[1].ble_key, "");
  await reconnect();
  state.rebootFails = true;
  await handlers.get("#reboot-control:click")();
  await handlers.get("#confirm-reboot:click")();
  assert.match(elements.get("#settings-note").textContent, /outcome is uncertain/);
  state.rebootFails = false;
  const rebootRequests = requestedUrls.filter(url => url.startsWith("/api/reboot?")).length;
  await handlers.get("#reboot-control:click")();
  await handlers.get("#confirm-reboot:click")();
  assert.equal(requestedUrls.filter(url => url.startsWith("/api/reboot?")).length, rebootRequests,
    "a server error with an unknown reboot outcome is not resent");
  await reconnect();
  await handlers.get("#reboot-control:click")();
  await handlers.get("#confirm-reboot:click")();
  assert.equal(requestedUrls.at(-1), "/api/reboot?board=board-a");
  await reconnect();
  state.rebootResponseError = true;
  const rebootBeforeConflict = requestedUrls.filter(url => url.startsWith("/api/reboot?")).length;
  await handlers.get("#reboot-control:click")();
  await handlers.get("#confirm-reboot:click")();
  assert.equal(requestedUrls.filter(url => url.startsWith("/api/reboot?")).length, rebootBeforeConflict + 1,
    `${elements.get("#reboot-control").disabled}; ${elements.get("#status-message").textContent}; `
    + elements.get("#settings-note").textContent);
  assert.match(elements.get("#settings-note").textContent, /Reboot outcome is uncertain; command was not resent/);
  state.rebootResponseError = false;
  await reconnect();
  let finishReboot;
  const rebootGate = new Promise(resolve => { finishReboot = resolve; });
  state.responses.set("/api/reboot", async options => {
    assert.deepEqual(JSON.parse(options.body), { confirm: true });
    await rebootGate;
    return { ok: true, json: async () => ({ accepted: true }) };
  });
  await handlers.get("#reboot-control:click")();
  const pendingReboot = handlers.get("#confirm-reboot:click")();
  await new Promise(resolve => setImmediate(resolve));
  elements.get("#board-select").value = "board-b";
  handlers.get("#board-select:change")();
  assert.equal(elements.get("#board-select").value, "board-a",
    "board selection stays locked while a command request is in flight");
  finishReboot();
  await pendingReboot;
  state.responses.delete("/api/reboot");
  assert.match(elements.get("#settings-note").textContent, /Reboot requested/);
  await reconnect();
  for (const name of ["#led-control:click", "#msc-control:click", "#self-test-start:click", "#confirm-share:click",
    "#confirm-return:click", "#settings-storage:change", "#settings-tcp-cli:change"]) {
    assert.equal(handlers.get(name), undefined, `${name} is not bound on ZephyrForge`);
  }
  assert.equal(requestedUrls.some(url => /^\/api\/(led|msc|self-test|console)/.test(url)), false);
  elements.get("#board-select").value = "board-b";
  handlers.get("#board-select:change")();
  await new Promise(resolve => setImmediate(resolve));
  assert.ok(requestedUrls.includes("/api/status?board=board-b"));
  assert.equal(elements.get("#wifi-settings").hidden, true);
});

test("wireless provisioning and cancellation preserve draft and uncertainty invariants", async context => {
  const {
    state, boardStatuses, handlers, elements, assertWifiVisible, requestedUrls, savedSettings, wirelessSettings,
    testedWireless, requestTimeouts, saveAndConfirm, switchBoard, reconnect,
  } = await appFixture(context);
  const connected = boardStatuses.get("board-b");
  await switchBoard("board-b");
  connected.hardware.capabilities = 0x96;
  connected.settings.radios = 3;
  state.wirelessStatus = { ble_enabled: true, ble_key_configured: true };
  connected.storage_stale = false;
  connected.msc = { enabled: false, transition_pending: false };
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.get("#wifi-settings").hidden, false);
  assert.equal(elements.get("#ble-settings").hidden, false);
  assert.equal(elements.get("#settings-wifi").checked, true);
  assert.equal(elements.get("#settings-ble").checked, true);
  assert.equal(elements.get("#wifi-ssid").value, "saved");
  assert.equal(elements.get("#wifi-state").textContent, "saved (192.168.1.9)");
  await switchBoard("board-b");
  const beforeWirelessReads = requestedUrls.filter(url => url.startsWith("/api/wireless?")).length;
  state.wirelessState = "connecting";
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.get("#wifi-state").textContent, "saved (connecting)");
  state.wirelessState = "failed";
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.get("#wifi-state").textContent, "saved (disconnected)");
  state.wirelessReadFails = true;
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.get("#wifi-state").textContent, "Unavailable");
  assert.match(elements.get("#wifi-state").title, /wireless down/);
  assert.equal(elements.get("#connection-label").textContent, "Connected");
  state.wirelessReadFails = false;
  state.wirelessState = "connected";
  await state.tick();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.get("#wifi-state").textContent, "saved (192.168.1.9)");
  assert.equal(requestedUrls.filter(url => url.startsWith("/api/wireless?")).length, beforeWirelessReads,
    "Wi-Fi status arrives with /api/status; no separate wireless polling");
  assert.equal(elements.get("#settings-save").disabled, true);
  assertWifiVisible("wifi");
  handlers.get("#wifi-other:click")();
  elements.get("#wifi-ssid").value = "new-network";
  handlers.get("#wifi-ssid:input")();
  elements.get("#wifi-password").value = "new-passphrase";
  handlers.get("#wifi-password:input")();
  assert.equal(elements.get("#settings-save").disabled, true, "unverified Wi-Fi credentials cannot be saved");
  let finishWirelessTest;
  state.wirelessTestGate = new Promise(resolve => { finishWirelessTest = resolve; });
  const testing = handlers.get("#wifi-connect:click")();
  assert.equal(elements.get("#board-select").disabled, true, "board selection locks immediately during a test");
  assert.equal(elements.get("#rescan-boards").disabled, true, "board rescan locks immediately during a test");
  await state.tick();
  assert.equal(elements.get("#board-select").disabled, true);
  assert.equal(elements.get("#rescan-boards").disabled, true);
  assert.equal(elements.get("#reboot-control").disabled, true);
  assert.equal(elements.get("#wifi-connect").textContent, "Testing…");
  const beforeSwitch = requestedUrls.length;
  elements.get("#board-select").value = "board-a";
  handlers.get("#board-select:change")();
  assert.equal(elements.get("#board-select").value, "board-b", "a rejected selection restores the actual board");
  assert.equal(requestedUrls.length, beforeSwitch, "board switching must not interrupt a pending test");
  finishWirelessTest();
  await testing;
  for (const timeout of [5000, 10000, 40000]) {
    assert.ok(requestTimeouts.includes(timeout), `expected a ${timeout} ms request deadline`);
  }
  state.wirelessTestGate = null;
  assert.deepEqual(testedWireless.at(-1), { ssid: "new-network", password: "new-passphrase" });
  elements.get("#wifi-ssid").value = "edited-network";
  handlers.get("#wifi-ssid:input")();
  elements.get("#wifi-password").value = "edited-passphrase";
  handlers.get("#wifi-password:input")();
  assert.equal(elements.get("#settings-save").disabled, true,
    "editing either credential invalidates the previously tested stage");
  await handlers.get("#wifi-connect:click")();
  assert.deepEqual(testedWireless.at(-1), { ssid: "edited-network", password: "edited-passphrase" });
  assert.equal(elements.get("#settings-save").disabled, false);
  assert.equal(elements.get("#settings-save").disabled, false, "staged wireless settings enable combined save");
  elements.get("#settings-ble").checked = true;
  handlers.get("#settings-ble:change")();
  handlers.get("#settings-save:click")();
  assert.equal(elements.get("#configuration-wireless-warning").hidden, false);
  assert.ok(elements.get("#configuration-dialog").getAttribute("aria-describedby")
    .includes("configuration-wireless-warning"));
  handlers.get("#cancel-configuration:click")();
  await handlers.get("#confirm-configuration:click")();
  assert.equal(wirelessSettings.length, 0);
  const settingsBefore = savedSettings.length;
  state.wirelessFailure = 409;
  await saveAndConfirm();
  assert.ok(requestTimeouts.includes(15000), "expected a 15000 ms save deadline");
  assert.equal(wirelessSettings.length, 1);
  assert.match(elements.get("#wifi-status").textContent, /Storage busy/);
  assert.match(elements.get("#settings-note").textContent, /Save failed: Storage busy/);
  assert.equal(elements.get("#settings-save").disabled, false, "a known rejection permits an explicit retry");
  assert.equal(elements.get("#wifi-password").value, "");
  state.wirelessFailure = 0;
  handlers.get("#settings-save:click")();
  const saving = handlers.get("#confirm-configuration:click")();
  assert.equal(elements.get("#board-select").disabled, true);
  assert.equal(elements.get("#rescan-boards").disabled, true);
  await saving;
  assert.equal(wirelessSettings.length, 2);
  assert.equal(savedSettings.length, settingsBefore, "one combined request, no separate settings save");
  assert.equal(requestedUrls.at(-1), "/api/wireless?board=board-b");
  assert.equal(wirelessSettings[1].confirm_reboot, true);
  assert.equal(wirelessSettings[1].wifi_enabled, true);
  assert.equal(wirelessSettings[1].ble_enabled, true);
  assert.equal(wirelessSettings[1].use_tested_wifi, true);
  assert.equal(wirelessSettings[1].ssid, "edited-network");
  assert.equal(Object.hasOwn(wirelessSettings[1], "password"), false);
  assert.deepEqual(wirelessSettings[1].board, { system_clock_mhz: 160, sdcard_profile: 0, radios: 3 });
  assert.match(elements.get("#wifi-status").textContent, /saved/);
  assert.match(elements.get("#settings-note").textContent, /Settings saved. Reboot requested/);
  assert.equal(elements.get("#settings-save").disabled, true);
  await reconnect();
  state.wirelessFailure = 503;
  assertWifiVisible("wifi");
  handlers.get("#wifi-other:click")();
  elements.get("#wifi-ssid").value = "uncertain-network";
  handlers.get("#wifi-ssid:input")();
  elements.get("#wifi-password").value = "new-passphrase";
  handlers.get("#wifi-password:input")();
  await handlers.get("#wifi-connect:click")();
  await saveAndConfirm();
  assert.equal(wirelessSettings.length, 3);
  assert.match(elements.get("#wifi-status").textContent, /uncertain/);
  await state.tick();
  await saveAndConfirm();
  assert.equal(wirelessSettings.length, 3);
  await switchBoard("board-a");
  assert.equal(elements.get("#wifi-password").value, "");
  const firstBoard = boardStatuses.get("board-a");
  state.wirelessStatus = null;
  firstBoard.hardware.capabilities |= 128;
  firstBoard.storage_stale = false;
  await state.tick();
  state.wirelessFailure = 409;
  state.wirelessError = "Wireless outcome is uncertain";
  await enableWifi(elements, handlers);
  assertWifiVisible("wifi");
  handlers.get("#wifi-other:click")();
  elements.get("#wifi-ssid").value = "mismatched-network";
  handlers.get("#wifi-ssid:input")();
  elements.get("#wifi-password").value = "new-passphrase";
  handlers.get("#wifi-password:input")();
  await handlers.get("#wifi-connect:click")();
  await saveAndConfirm();
  assert.equal(wirelessSettings.length, 4);
  assert.match(elements.get("#wifi-status").textContent, /Wireless outcome is uncertain/);
  await state.tick();
  await saveAndConfirm();
  assert.equal(wirelessSettings.length, 4);
  await switchBoard("board-b");
  assert.equal(elements.get("#wifi-connect").disabled, true, "board B retains its earlier unresolved save");
  connected.command_outcome_uncertain = true;
  connected.command_resync_supported = true;
  await state.tick();
  await handlers.get("#command-resync:click")();
  await enableWifi(elements, handlers);
  assertWifiVisible("wifi");
  elements.get("#wifi-ssid").value = "timed-out-network";
  handlers.get("#wifi-ssid:input")();
  state.wirelessTestError = new DOMException("HTTP deadline", "TimeoutError");
  const beforeTimeout = testedWireless.length;
  await handlers.get("#wifi-connect:click")();
  assert.equal(testedWireless.length, beforeTimeout + 1, "timed-out tests are not replayed");
  assert.match(elements.get("#wifi-status").textContent, /timed out.*uncertain/);
  await state.tick();
  assert.equal(elements.get("#wifi-connect").disabled, true);
  assert.equal(elements.get("#settings-save").disabled, true);
  connected.command_outcome_uncertain = true;
  connected.command_resync_supported = true;
  await state.tick();
  assert.equal(elements.get("#command-resync").hidden, false);
  await handlers.get("#command-resync:click")();
  assert.equal(connected.command_outcome_uncertain, false);
  assert.equal(elements.get("#command-resync").hidden, true);
  assert.equal(requestedUrls.at(-1), "/api/status?board=board-b");
});
