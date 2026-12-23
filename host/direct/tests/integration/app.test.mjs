// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { BoardSession } from "../../web/js/board/session.mjs";
import { decodeIdentityReport, decodeConfigReport } from "../../web/js/protocol/codec.mjs";
import { identity, config, patchState } from "../support/fixtures.mjs";
import { fakeConnection, storage, emit } from "../support/fixtures.mjs";
import { createDocument } from "../support/dom.mjs";
import { mountDashboard } from "../../web/js/ui/dashboard.mjs";
import { createTimerScope } from "../../web/js/timers.mjs";

test("save completions own their original draft", async () => {
  const previous = { document: globalThis.document, window: globalThis.window };
  globalThis.window = { addEventListener() {}, removeEventListener() {} };
  try {
    for (const outcome of ["resolve", "reject", "dispose"]) {
      const { document, element: el, fire } = createDocument();
      globalThis.document = document;
      const { client, device } = fakeConnection();
      const ready = async () => {
        await client.connect();
        emit(device, 10, storage());
        await client.readWireless();
        await null;
      };
      await ready();
      let resolveSave, rejectSave;
      client.saveConfiguration = () => new Promise((resolve, reject) => {
        resolveSave = resolve;
        rejectSave = reject;
      });
      const timers = createTimerScope();
      const dashboard = mountDashboard({ session: client, timers,
        environment: { secure: true, hid: true, now: Date.now, generateKey: () => "ab".repeat(32) } });
      try {
        await null;
        el("#direct-settings-ble").checked = true;
        await fire("#direct-settings-ble", "change");
        await fire("#direct-ble-generate", "click");
        await null;
        await fire("#settings-save", "click");
        const saving = fire("#confirm-configuration", "click");
        assert.equal(typeof resolveSave, "function", outcome);
        await client.disconnect();
        await null;
        if (outcome === "dispose") dashboard.dispose();
        else await ready();
        if (outcome !== "dispose") {
          el("#direct-settings-ble").checked = true;
          await fire("#direct-settings-ble", "change");
          await fire("#direct-ble-generate", "click");
        }
        await null;
        const key = el("#direct-ble-secret").value;
        if (outcome === "resolve") resolveSave(null);
        else rejectSave(new Error("Old save failed"));
        await saving;
        await null;
        assert.equal(el("#direct-ble-secret").value, key, `${outcome}: newer key is preserved`);
        assert.doesNotMatch(el("#settings-note").textContent, /Settings saved|Old save failed/, outcome);
      } finally { dashboard.dispose(); client.dispose(); timers.dispose(); }
    }
  } finally { globalThis.document = previous.document; globalThis.window = previous.window; }
});

const memorySessionStorage = () => {
  const saved = new Map();
  return { getItem: key => saved.get(key) ?? null, setItem: (key, value) => saved.set(key, value),
    removeItem: key => saved.delete(key) };
};

test("Direct UI preserves radio drafts and separates confirmed reboot", async context => {
  const saved = {
    document: globalThis.document, window: globalThis.window,
    location: globalThis.location,
    navigator: Object.getOwnPropertyDescriptor(globalThis, "navigator"),
    secure: Object.getOwnPropertyDescriptor(globalThis, "isSecureContext"),
    sessionStorage: Object.getOwnPropertyDescriptor(globalThis, "sessionStorage"),
  };
  const prototypes = new Map(["connect", "saveWireless", "reboot"].map(name =>
    [name, BoardSession.prototype[name]]));
  const { document, element: el, fire } = createDocument();
  const windowHandlers = new Map();
  let client;
  /** Apply a client change and flush the dashboard's coalesced refresh. */
  const sync = async changes => { patchState(client, changes); await null; };
  const commands = [];
  globalThis.document = document;
  globalThis.window = { confirm() { assert.fail("Use styled dialogs, not browser confirmations"); },
    addEventListener(type, handler) { windowHandlers.set(type, handler); } };
  globalThis.location = { hostname: "localhost" };
  context.mock.method(globalThis, "fetch", async url => assert.fail(`Direct makes no network request: ${url}`));
  Object.defineProperty(globalThis, "navigator", { configurable: true, value: { hid: new EventTarget() } });
  Object.defineProperty(globalThis, "isSecureContext", { configurable: true, value: true });
  Object.defineProperty(globalThis, "sessionStorage", { configurable: true, value: memorySessionStorage() });
  BoardSession.prototype.connect = async function () {
    client = this;
    const hardware = decodeIdentityReport(identity());
    patchState(this, { connected: true, hardware, settings: decodeConfigReport(config(), hardware),
      settings_supported: true, freshness: { 3: "fresh", 10: "fresh" },
      memory: { sample_valid: true, initialized: true },
      wireless: { ssid: "", wifi_enabled: false, ble_enabled: false, ble_key_configured: false } });
  };
  BoardSession.prototype.saveWireless = async function (intent) {
    commands.push(["save", intent]);
    patchState(this, { settings: { ...this.state.settings, ...intent.board } });
    return { ...this.state.wireless, ble_enabled: intent.ble_enabled, ble_key_configured: true };
  };
  BoardSession.prototype.reboot = async confirmed => { commands.push(["reboot", confirmed]); };
  try {
    await import(`../../web/js/app.mjs?test=${Date.now()}`);
    await fire("#usb-open", "click");
    await fire("#usb-connect", "click");
    assert.equal(el("#settings-note").hidden, true);
    assert.equal(el("#status-message").hidden, false);
    const label = el("#connection-label");
    let labelText = label.textContent;
    let renders = 0;
    Object.defineProperty(label, "textContent", { configurable: true, get: () => labelText,
      set: value => { renders++; labelText = value; } });
    for (const error of ["first", "second", null]) patchState(client, { error });
    assert.equal(renders, 0, "client changes render asynchronously");
    await null;
    assert.equal(renders, 0, "a coalesced refresh does not rewrite an unchanged connection label");
    await sync({ recovery_message: "Pending command result confirmed after reconnect." });
    assert.equal(el("#status-message").textContent, "Pending command result confirmed after reconnect.");
    await sync({ recovery_message: null });
    assert.equal(el("#settings-save").disabled, true);
    el("#direct-settings-ble").checked = true; await fire("#direct-settings-ble", "change"); await null;
    await sync({ error: null });
    assert.equal(el("#direct-settings-ble").checked, true);
    await fire("#direct-ble-generate", "click");
    await null;
    await fire("#settings-save", "click");
    assert.deepEqual(commands, []);
    assert.equal(el("#configuration-dialog").open, true);
    assert.match(el("#configuration-dialog-profile").textContent, /Bluetooth: Enabled/);
    await fire("#cancel-configuration", "click");
    await fire("#confirm-configuration", "click");
    assert.deepEqual(commands, []);
    await fire("#settings-save", "click");
    await fire("#confirm-configuration", "click");
    assert.equal(commands[0][0], "save");
    assert.deepEqual(commands[0][1].board, { system_clock_mhz: 0, sdcard_profile: 0, radios: 2 });
    assert.match(commands[0][1].ble_key, /^[0-9a-f]{64}$/);
    await fire("#settings-reboot", "click");
    assert.equal(commands.length, 1);
    assert.equal(el("#reboot-dialog").open, true);
    const escape = Object.assign(new Event("keydown", { cancelable: true }), { key: "Escape" });
    el("#reboot-dialog").dispatchEvent(escape);
    assert.equal(el("#reboot-dialog").open, false);
    await fire("#confirm-reboot", "click");
    assert.equal(commands.length, 1);
    await fire("#settings-reboot", "click");
    await fire("#confirm-reboot", "click");
    assert.deepEqual(commands[1], ["reboot", true]);
    client.benchmark = async (...args) => { commands.push(["benchmark", ...args]); };
    const openBenchmark = async () => {
      el("#benchmark-start").disabled = false;
      await fire("#benchmark-start", "click");
      assert.equal(el("#benchmark-start-dialog").open, true);
    };
    el("#benchmark-size").value = "8";
    await openBenchmark();
    assert.match(el("#benchmark-start-warning").textContent, /8 MiB.*card wear/);
    await fire("#cancel-benchmark-start", "click");
    await fire("#confirm-benchmark-start", "click");
    assert.equal(commands.length, 2, "a cancelled benchmark sends nothing");
    await openBenchmark();
    const hardware = client.state.hardware;
    await sync({ hardware: { ...hardware, serial_number: "0000000000000000" } });
    await fire("#confirm-benchmark-start", "click");
    await null;
    assert.equal(commands.length, 2, "a replaced board must not inherit the confirmation");
    assert.equal(el("#status-message").textContent, "Board changed; reopen the benchmark.");
    await sync({ hardware });
    await openBenchmark();
    await fire("#confirm-benchmark-start", "click");
    assert.deepEqual(commands[2], ["benchmark", true, 8, true]);
    client.setMsc = async (...args) => { commands.push(["msc", ...args]); };
    await sync({ memory: { ...client.state.memory, msc: { enabled: false, transition_pending: false } } });
    el("#msc-toggle").disabled = false;
    await fire("#msc-toggle", "click");
    const storageDialog = el("#msc-dialog");
    assert.equal(storageDialog.open, true);
    await sync({ hardware: { ...hardware, serial_number: "0000000000000000" } });
    await fire("#confirm-msc", "click");
    await null;
    assert.equal(commands.length, 3, "a replaced board must not inherit USB storage confirmation");
    await sync({ hardware });
    el("#msc-toggle").disabled = false;
    await fire("#msc-toggle", "click");
    await fire("#confirm-msc", "click");
    assert.deepEqual(commands[3], ["msc", true, false]);
    await sync({ outcome_uncertain: true });
    assert.equal(el("#settings-save").disabled, true);
    assert.equal(el("#settings-reboot").disabled, true);
    await fire("#recovery-abandon", "click");
    assert.equal(el("#recovery-abandon-dialog").open, true);
    assert.match(el("#recovery-abandon-warning").textContent, /does not undo or verify/);
    await fire("#cancel-recovery-abandon", "click");
    assert.equal(client.state.outcome_uncertain, true);
    await fire("#recovery-abandon", "click");
    await fire("#confirm-recovery-abandon", "click");
    assert.equal(client.state.outcome_uncertain, false);
    assert.match(el("#status-message").textContent, /outcome remains unknown/);
    await sync({ outcome_uncertain: false, freshness: { 3: "stale", 10: "stale" }, runtime: null });
    assert.equal(el("#settings-save").disabled, true);
    let now = Date.now();
    client.now = () => now;
    context.mock.method(Date, "now", () => now);
    let reads = 0;
    let wifiState = 2;
    let failure = false;
    let delayed = null;
    const device = new EventTarget();
    device.receiveFeatureReport = async id => {
      assert.equal(id, 12);
      reads++;
      if (failure) throw new Error("device read failed");
      if (delayed) return delayed;
      const report = new Uint8Array(48);
      report.set([2, wifiState, 0, 0, 1]);
      if (wifiState === 2) report.set([192, 168, 1, 9], 5);
      report[9] = 7;
      report.set(new TextEncoder().encode("HomeDev"), 10);
      return report;
    };
    client.transport.device = device;
    await sync({ settings: { ...client.state.settings, radios: 1 },
      hardware: { ...client.state.hardware, capabilities: client.state.hardware.capabilities | 128 } });
    client.polling.enabled = true;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(el("#direct-wifi-state").textContent, "HomeDev (192.168.1.9)");
    assert.equal(el("#direct-wifi-state").children.length, 0);
    assert.equal(reads, 1);
    wifiState = 1;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(reads, 1, "polls inside the interval must not read Feature 12");
    now += 2000;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(el("#direct-wifi-state").textContent, "HomeDev (connecting)");
    assert.equal(el("#direct-wifi-state").children.length, 0);
    failure = true;
    now += 2000;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(el("#direct-wifi-state").textContent, "HomeDev (connecting)",
      "one failed poll retains a fresh snapshot");
    now += 4000;
    client.expireReports(); await null;
    assert.equal(el("#direct-wifi-state").textContent, "Unavailable");
    assert.match(el("#direct-wifi-state").title, /stale/);
    failure = false;
    let finishRead;
    delayed = new Promise(resolve => { finishRead = resolve; });
    now += 2000;
    client.pollWireless();
    client.connection.clear();
    finishRead(new Uint8Array(48));
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(client.state.wireless, null, "a late report must not repopulate a disconnected board");
    assert.equal(el("#direct-wifi-state").textContent, "--");
  } finally {
    windowHandlers.get("pagehide")?.();
    for (const [name, method] of prototypes) BoardSession.prototype[name] = method;
    globalThis.document = saved.document; globalThis.window = saved.window;
    if (saved.location === undefined) delete globalThis.location;
    else globalThis.location = saved.location;
    if (saved.navigator) Object.defineProperty(globalThis, "navigator", saved.navigator);
    else delete globalThis.navigator;
    if (saved.secure) Object.defineProperty(globalThis, "isSecureContext", saved.secure);
    else delete globalThis.isSecureContext;
    if (saved.sessionStorage) Object.defineProperty(globalThis, "sessionStorage", saved.sessionStorage);
    else delete globalThis.sessionStorage;
  }
});
