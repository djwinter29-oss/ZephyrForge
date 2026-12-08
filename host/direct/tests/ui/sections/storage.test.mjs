// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { withDocument, snapshot } from "../../support/view.mjs";
import { CAP, REPORT } from "../../../web/js/protocol/constants.mjs";
import { deriveStorageViewModel } from "../../../web/js/ui/sections/storage.mjs";

test("initialized unmounted storage retains hardware identity without claiming mount readiness", () => {
  const state = snapshot();
  state.filesystem_format = "unknown";
  state.memory = { ...state.memory, capacity_bytes: 64 * 1024 ** 3, bus_clock_hz: 25000000,
    manufacturer: { id: 3, product_name: "SD64G", product_revision: "1.0",
      manufacture_year: 2026, manufacture_month: 11, serial_number: 0x12345678 } };
  const model = deriveStorageViewModel(state);
  assert.equal(model.text["memory-state"], "Not mounted");
  assert.match(model.text["memory-note"], /initialized but filesystem not mounted/);
  assert.equal(model.text["memory-filesystem"], "Unknown");
  assert.equal(model.text["memory-speed"], "25 MHz");
  assert.match(model.text["memory-product"], /SD64G/);
  assert.equal(model.text["memory-serial"], "12345678");
});

test("storage does not infer absence from an unavailable sample or mount from cached format", () =>
  withDocument((el, renderStatus) => {
  const state = snapshot();
  state.memory.sample_valid = false; state.memory.presence_known = false; state.memory.initialized = false;
  renderStatus(state);
  assert.equal(el('[aria-labelledby="memory-title"]').hidden, true);
  assert.equal(el("#memory-note").textContent, "");
  assert.equal(el("#memory-state").textContent, "Busy");
  state.memory.sample_valid = true; state.memory.presence_known = true; state.memory.present = false;
  renderStatus(state);
  assert.equal(el('[aria-labelledby="memory-title"]').hidden, true);
  state.memory.present = true; state.memory.initialized = false;
  renderStatus(state);
  assert.equal(el('[aria-labelledby="memory-title"]').hidden, false);
  assert.equal(el("#memory-note").textContent,
    "Card detected but not initialized; check UART logs and SD-card wiring.");
  state.memory.presence_known = false; state.memory.present = false;
  renderStatus(state);
  assert.equal(el("#memory-note").textContent, "No card mounted; check card insertion and SD-card wiring.");
}));

test("Direct dashboard retains storage visibility through stale reports without claiming readiness", () =>
  withDocument((el, renderStatus) => {
    for (const render of [renderStatus]) {
      render({ connected: false });
      const state = snapshot();
      state.memory.present = false;
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true);

      state.memory = null;
      state.storage_stale = true;
      state.freshness[10] = "stale";
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true,
        "A missing report must not reveal absent storage");

      state.memory = { sample_valid: true, presence_known: true, present: true, initialized: true, configured: true };
      state.storage_stale = false;
      state.freshness[10] = "fresh";
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, false, "Confirmed card insertion must update layout");
      state.memory = null;
      state.storage_stale = true;
      state.freshness[10] = "stale";
      render(state);
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, false);
      assert.equal(el("#memory-size").textContent, "--", "Stale readings must not be presented as live");

      render({ connected: false });
      assert.equal(el('[aria-labelledby="memory-title"]').hidden, true, "Disconnect must clear confirmed presence");
    }
  }));

test("storage stays hidden until detected but keeps detected initialization failures visible", () =>
  withDocument((el, renderStatus) => {
    const section = el('[aria-labelledby="memory-title"]');
    renderStatus({ connected: false });
    assert.equal(section.hidden, true);
    const state = snapshot();
    state.memory = { configured: true, sample_valid: true, initialized: false, presence_known: false, present: null };
    renderStatus(state);
    assert.equal(section.hidden, true);
    state.memory = { ...state.memory, presence_known: true, present: true };
    renderStatus(state);
    assert.equal(section.hidden, false);
    assert.match(el("#memory-note").textContent, /not initialized/);
    renderStatus({ ...state, memory: { configured: true, sample_valid: false } });
    assert.equal(section.hidden, false);
    renderStatus({ ...state, memory: null, freshness: { 10: "stale" } });
    assert.equal(section.hidden, false);
    state.memory = { ...state.memory, presence_known: false, present: null };
    renderStatus(state);
    assert.equal(section.hidden, true);
    state.memory.initialized = true;
    renderStatus(state);
    assert.equal(section.hidden, false, "Successful initialization establishes card detection");
  }));

test("busy storage retains card details without a message, but disconnected or replaced media clears them", () =>
  withDocument((el, renderStatus) => {
    const state = snapshot();
    state.memory = { ...state.memory, mode: "sdmmc", bus_clock_hz: 25000000, speed_mode: 1,
      capacity_bytes: 127865454592, manufacturer: { id: 3, product_name: "SB128", product_revision: "8.0",
        manufacture_year: 2020, manufacture_month: 1, serial_number: 4089330880 } };
    const busy = { ...state, memory: { configured: true, sample_valid: false } };
    renderStatus(state);
    const ids = ["#memory-speed", "#memory-size", "#memory-filesystem",
      "#memory-manufacturer", "#memory-product", "#memory-serial"];
    const details = ids.map(id => el(id).textContent);
    assert.equal(el("#memory-speed").textContent, "25 MHz");
    assert.equal(el("#memory-manufacturer").textContent, "SanDisk (0x03)");
    assert.equal(el("#storage-freshness").hidden, true);
    for (let sample = 0; sample < 3; sample++) {
      renderStatus(busy);
      assert.equal(el("#memory-state").textContent, "Busy");
      assert.equal(el("#memory-note").hidden, true);
      assert.deepEqual(ids.map(id => el(id).textContent), details);
    }
    for (const invalidation of [
      { ...state, connected: false, memory: null },
      { ...state, memory: { configured: true, sample_valid: true, initialized: false, present: false } },
    ]) {
      renderStatus(state);
      renderStatus(invalidation);
      renderStatus(busy);
      assert.equal(el("#memory-speed").textContent, "--");
    }
  }));

test("card details survive stale benchmark admission and clear on removal or disconnect", () =>
  withDocument((el, renderStatus) => {
    const state = snapshot();
    state.memory = { ...state.memory, bus_clock_hz: 40000000, capacity_bytes: 64 * 1024 ** 3,
      manufacturer: { id: 3, product_name: "SD64G", product_revision: "1.0",
        manufacture_year: 2026, manufacture_month: 11, serial_number: 0x12345678 } };
    renderStatus(state);
    const ids = ["#memory-speed", "#memory-size", "#memory-filesystem",
      "#memory-manufacturer", "#memory-product", "#memory-serial"];
    const details = ids.map(id => el(id).textContent);
    const stale = { ...state, memory: null, filesystem_format: null, freshness: { 10: "stale" } };
    renderStatus(stale);
    assert.deepEqual(ids.map(id => el(id).textContent), details);
    assert.notEqual(el("#memory-state").textContent, "Ready");
    assert.match(el("#memory-note").textContent, /last-known.*fresh storage status/);
    assert.equal(stale.memory, null, "Display history must not replace live operation state");
    const busy = { ...state, memory: { configured: true, sample_valid: false },
      freshness: { 10: "fresh", 11: "fresh" },
      self_test: { active: true, state: "writing", progress_percent: 1, mismatch_count: 0 } };
    renderStatus(busy);
    assert.deepEqual(ids.map(id => el(id).textContent), details);
    assert.equal(el("#memory-state").textContent, "Busy (benchmarking)");
    for (const invalidation of [
      { ...state, connected: false, memory: null },
      { ...state, memory: { configured: true, sample_valid: true, presence_known: true, present: false } },
      { ...state, memory: { configured: true, sample_valid: true, present: true, initialized: false } },
    ]) {
      renderStatus(state);
      renderStatus(invalidation);
      renderStatus(busy);
      assert.equal(el("#memory-size").textContent, "--");
      assert.equal(el("#memory-product").textContent, "--");
    }
    renderStatus({ ...state, memory: { ...state.memory, capacity_bytes: 2 * 1024 ** 3,
      manufacturer: { ...state.memory.manufacturer, product_name: "NEWSD" } } });
    assert.equal(el("#memory-size").textContent, "2.00 GiB");
    assert.match(el("#memory-product").textContent, /NEWSD/);
  }));

test("storage view models retain only their explicitly supplied display history", () => {
  const snapshot = { connected: true, memory: {
    configured: true, initialized: true, sample_valid: true, capacity_bytes: 1048576,
  } };
  const previous = deriveStorageViewModel(snapshot).retained;
  Object.freeze(previous);
  const busy = { ...snapshot, memory: { configured: true, sample_valid: false } };
  assert.equal(deriveStorageViewModel(busy, previous).text["memory-size"], "1.00 MiB");
  assert.equal(deriveStorageViewModel(busy).text["memory-size"], "--",
    "a separate view cannot inherit another view's retained card details");
  assert.equal(deriveStorageViewModel({ connected: false }).retained.details, null);
});

test("benchmark modal summarizes fresh progress and withholds stale progress", () =>
  withDocument((el, renderStatus) => {
    const state = snapshot();
    state.hardware.capabilities |= CAP.SELF_TEST;
    state.freshness[REPORT.BENCHMARK] = "fresh";
    state.self_test = { active: true, state: "writing", progress_percent: 36.5 };
    renderStatus(state);
    assert.equal(el("#benchmark-open").hidden, false);
    assert.equal(el("#benchmark-summary").textContent, "Running · 36.5%");
    assert.equal(el("#benchmark-progress").hidden, false);
    assert.equal(el("#benchmark-progress-row").hidden, false);
    assert.equal(el("#benchmark-progress").value, 36.5);

    renderStatus({ ...state, freshness: { ...state.freshness, [REPORT.BENCHMARK]: "stale" } });
    assert.equal(el("#benchmark-progress").hidden, true);
    assert.equal(el("#benchmark-progress-row").hidden, true);
    assert.equal(el("#benchmark-summary").textContent, "Waiting for fresh status");

    renderStatus({ ...state, self_test: { active: false, state: "passed", progress_percent: 100 } });
    assert.equal(el("#benchmark-summary").hidden, true);
    assert.equal(el("#benchmark-state").textContent, "passed (100.0%)",
      "successful results remain available inside the modal");
    renderStatus({ ...state, self_test: { active: false, state: "failed" } });
    assert.equal(el("#benchmark-summary").hidden, false, "failures remain visible on the main page");
  }));
