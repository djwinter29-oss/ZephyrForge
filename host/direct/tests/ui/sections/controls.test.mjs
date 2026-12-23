// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { deriveControlsViewModel, renderControls } from "../../../web/js/ui/sections/controls.mjs";
import { deriveOperationEligibility } from "../../../web/js/state/selectors.mjs";
import { snapshot, withDocument } from "../../support/view.mjs";

const ui = (state, changes = {}) => ({ eligibility: deriveOperationEligibility(state), formBusy: false,
  settingsMessage: null, settingsDirty: true, wirelessDirty: false, wirelessSaveBlockReason: null,
  ...changes });
const environment = { secure: true, hid: true };

test("Pico W LED control is shown only when the firmware advertises it", () => withDocument(element => {
  const state = snapshot();
  state.hardware = { ...state.hardware, board_model: 3, transport: null, capabilities: 0x86 };
  renderControls(state, ui(state), environment);
  assert.equal(element("#led-control").hidden, true);
  state.hardware.capabilities |= 1;
  renderControls(state, ui(state), environment);
  assert.equal(element("#led-control").hidden, false);
  assert.equal(element("select#led-colour").options.find(option => option.value === "1").textContent, "On");
}));

test("USB button shows the board's short identity with an accessible connection label", () => {
  const state = { ...snapshot(), link: "usb",
    hardware: { ...snapshot().hardware, board_model: 1, serial_number: "50787d173e8c0000" } };
  assert.equal(deriveControlsViewModel(state, ui(state), environment).text["usb-open"], "ZF-73E8C");
  withDocument(element => {
    renderControls(state, ui(state), environment);
    assert.equal(element("#usb-open").textContent, "ZF-73E8C");
    assert.equal(element("#usb-open").ariaLabel, "USB connection: ZF-73E8C");
    const disconnected = { ...state, connected: false };
    renderControls(disconnected, ui(disconnected), environment);
    assert.equal(element("#usb-open").textContent, "USB");
    assert.equal(element("#usb-open").ariaLabel, "USB connection");
  });
  const pico = { ...state, hardware: { ...state.hardware, board_model: 3, serial_number: "12345673e770abcd" } };
  assert.equal(deriveControlsViewModel(pico, ui(pico), environment).text["usb-open"], "ZF-3E770");
  const invalid = { ...state, hardware: { ...state.hardware, serial_number: "invalid" } };
  assert.equal(deriveControlsViewModel(invalid, ui(invalid), environment).text["usb-open"], "USB");
});

test("a local wireless workflow locks MSC controls as well as save and reboot", () => {
  const state = { ...snapshot(), link: "usb" };
  state.settings.board_flags = 0x45;
  state.memory = { ...state.memory, initialized: false, sample_valid: false,
    msc: { enabled: true, transition_pending: false } };
  assert.equal(deriveControlsViewModel(state, ui(state), environment).disabled["msc-toggle"], false);
  const busy = deriveControlsViewModel(state, ui(state, { formBusy: true }), environment);
  assert.equal(busy.disabled["msc-toggle"], true);
  assert.equal(busy.text["msc-toggle"], "Return to firmware");
});

test("USB drive control follows confirmed ownership and refuses unknown status", () => {
  const state = { ...snapshot(), link: "usb" };
  state.settings.board_flags = 0x45;
  state.memory = { ...state.memory, msc: { enabled: false, transition_pending: false } };
  assert.equal(deriveControlsViewModel(state, ui(state), environment).text["msc-toggle"], "Enable USB drive");
  state.memory.msc.enabled = true;
  assert.equal(deriveControlsViewModel(state, ui(state), environment).text["msc-toggle"], "Return to firmware");
  state.memory.msc.enabled = undefined;
  assert.equal(deriveControlsViewModel(state, ui(state), environment).disabled["msc-toggle"], true);
});

test("save and reboot wait for fresh storage and name the same reason the session would", () => {
  const state = { ...snapshot(), link: "usb", settings_supported: true, freshness: { 3: "fresh", 10: "stale" } };
  const model = deriveControlsViewModel(state, ui(state), environment);
  assert.equal(model.disabled["settings-save"], true);
  assert.equal(model.titles["settings-reboot"], "Fresh storage status required");
  assert.equal(model.text["settings-note"], "Waiting for fresh storage status.");
  const busy = deriveControlsViewModel(state, ui(state, { formBusy: true }), environment);
  assert.equal(busy.titles["settings-save"], "Finish the wireless operation first.");
  const blocked = deriveControlsViewModel({ ...snapshot(), link: "usb", settings_supported: true },
    ui(snapshot(), { wirelessDirty: true, wirelessSaveBlockReason: "Test the network first." }), environment);
  assert.equal(blocked.titles["settings-save"], "Test the network first.");
  assert.equal(blocked.disabled["settings-save"], true);
});

test("unsupported browsers explain the WebHID requirements", () => {
  const state = { ...snapshot(), connected: false, link: "usb" };
  const model = deriveControlsViewModel(state, ui(state), { secure: false, hid: false });
  assert.match(model.text["usb-connection-status"], /USB HID requires/);
  assert.equal(model.disabled["usb-connect"], true);
});
