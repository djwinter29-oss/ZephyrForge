// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { bindWirelessForm, renderWirelessStatus } from "../../src/js/dashboard/wireless-form.mjs";
import { renderStatus } from "../../src/js/dashboard/view.mjs";
import { domFixture } from "../support/dom-fixture.mjs";

function formFixture(context, overrides = {}) {
  const previous = globalThis.document;
  const fixture = domFixture();
  const el = id => fixture.el(`#${id}`);
  el("wifi-panel").hidden = true;
  el("settings-wifi").checked = true;
  el("settings-ble").checked = false;
  globalThis.document = fixture.document;
  const form = bindWirelessForm({
    ready: () => true, supported: () => true,
    test: async () => ({ ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) }),
    cancelTest: async () => {},
    ...overrides,
  });
  form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: false,
    ble_key_configured: false, tcp_cli_enabled: false });
  context.after(() => { form.reset(); globalThis.document = previous; });
  return { form, el };
}

function deferred() {
  let resolve, reject;
  const promise = new Promise((res, rej) => { resolve = res; reject = rej; });
  return { promise, resolve, reject };
}

test("Wi-Fi-only boards retain temporary scans while hiding Bluetooth provisioning", async context => {
  let scans = 0;
  const { el } = formFixture(context, { settingsSupported: () => false, scan: async () => { ++scans; return []; } });
  assert.equal(el("wifi-settings").hidden, false);
  assert.equal(el("ble-settings").hidden, true);
  assert.match(el("wireless-summary").textContent, /temporary/);
  await el("wifi-scan").fire("click");
  assert.equal(scans, 1);
});

test("radio sections follow checkboxes without losing untested drafts", async context => {
  let scans = 0, tests = 0;
  const { form, el } = formFixture(context, {
    scan: async () => { scans++; return []; },
    test: async () => { tests++; return {}; },
  });
  form.initialize({ ssid: "", wifi_enabled: false, ble_enabled: false, ble_key_configured: false });
  assert.equal(el("wifi-panel").hidden, true);
  assert.equal(el("wifi-scan").hidden, true);
  assert.equal(el("wifi-connect").hidden, true);
  assert.equal(el("wifi-cancel").hidden, true);
  assert.equal(el("ble-key-panel").hidden, true);
  await el("wifi-scan").fire("click");
  await el("wifi-connect").fire("click");
  assert.equal(scans, 0);
  assert.equal(tests, 0);

  el("settings-wifi").checked = true;
  await el("settings-wifi").fire("change");
  el("wifi-ssid").value = "draft";
  await el("wifi-ssid").fire("input");
  el("wifi-password").value = "draft-password";
  await el("wifi-password").fire("input");
  el("settings-wifi").checked = false;
  await el("settings-wifi").fire("change");
  assert.equal(el("wifi-panel").hidden, true);
  el("settings-wifi").checked = true;
  await el("settings-wifi").fire("change");
  assert.equal(el("wifi-panel").hidden, false);
  assert.equal(el("wifi-ssid").value, "draft");
  assert.equal(el("wifi-password").value, "draft-password");

  el("settings-ble").checked = true;
  await el("settings-ble").fire("change");
  await el("ble-generate").fire("click");
  const key = el("ble-key").value;
  el("settings-ble").checked = false;
  await el("settings-ble").fire("change");
  assert.equal(el("ble-key-panel").hidden, true);
  el("settings-ble").checked = true;
  await el("settings-ble").fire("change");
  assert.equal(el("ble-key-panel").hidden, false);
  assert.equal(el("ble-key").value, key);
});

test("disabling a tested Wi-Fi draft keeps cleanup visible until a failed cancellation is retried", async context => {
  const pending = deferred();
  const { el } = formFixture(context, { cancelTest: () => pending.promise });
  await el("wifi-connect").fire("click");
  el("settings-wifi").checked = false;
  await el("settings-wifi").fire("change");
  assert.equal(el("wifi-panel").hidden, true);
  assert.equal(el("wifi-scan").hidden, true);
  assert.equal(el("wifi-cancel").hidden, false);
  assert.equal(el("wifi-cancel").disabled, true);
  pending.reject(new Error("cleanup failed"));
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(el("settings-wifi").checked, true);
  assert.equal(el("wifi-cancel").hidden, false);
  assert.equal(el("wifi-cancel").disabled, false);
  assert.match(el("wireless-summary").textContent, /cleanup failed/);
});

test("inline Wi-Fi settings preserve saved and drafted radio choices", async context => {
  let changes = 0;
  const { form, el } = formFixture(context, { changed: () => { changes++; } });
  form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: false, ble_key_configured: true });
  for (const [radio, saved, drafted] of [["wifi", true, false]]) {
    const select = el(`settings-${radio}`);
    assert.equal(el("wifi-panel").hidden, false);
    assert.equal(select.checked, saved);
    assert.equal(form.dirty(), false);
    assert.equal(changes, 0);
    select.checked = drafted;
    await select.fire("change");
    const request = form.request();
    const previousChanges = changes;
    form.update();
    assert.equal(select.checked, drafted);
    assert.deepEqual(form.request(), request);
    assert.equal(changes, previousChanges);
    form.reset();
    form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: false, ble_key_configured: true });
    changes = 0;
  }
});

test("inline Wi-Fi controls respect readiness and support without changing radio choices", async context => {
  let ready = true, supported = true;
  const { form, el } = formFixture(context, { ready: () => ready, supported: () => supported });
  for (const gate of ["ready", "supported"]) {
    ready = gate !== "ready";
    supported = gate !== "supported";
    form.update();
    for (const radio of ["wifi"]) {
      const select = el(`settings-${radio}`);
      assert.equal(el("wifi-panel").hidden, gate === "supported");
      assert.equal(el("wifi-scan").disabled, true);
      assert.equal(select.checked, radio === "wifi");
      assert.equal(form.dirty(), false);
    }
  }
});

test("inline Wi-Fi settings report readiness failures without replacing their current status", async context => {
  let ready = true;
  const { form, el } = formFixture(context, {
    ready: () => ready,
    readinessMessage: () => ready ? null : "Board status unavailable; Wi-Fi tests are disabled.",
  });
  assert.equal(el("wifi-panel").hidden, false);
  el("wifi-status").textContent = "Scanning for nearby networks…";
  ready = false;
  form.update();
  assert.equal(el("wifi-readiness").hidden, false);
  assert.match(el("wifi-readiness").textContent, /Board status unavailable/);
  assert.equal(el("wifi-status").textContent, "Scanning for nearby networks…");
  assert.equal(el("wifi-scan").disabled, true);
  ready = true;
  form.update();
  assert.equal(el("wifi-readiness").hidden, true);
  assert.equal(el("wifi-readiness").textContent, "");
});

test("inline Wi-Fi status follows edits and resets between boards", async context => {
  const { form, el } = formFixture(context);
  await el("wifi-connect").fire("click");
  assert.match(el("wifi-status").textContent, /Connected to/);
  el("wifi-password").value = "changed";
  await el("wifi-password").fire("input");
  assert.match(el("wifi-status").textContent, /Test the connection before saving/);
  el("wifi-password-label").hidden = true;
  el("wifi-progress").hidden = false;
  form.reset();
  form.update();
  assert.equal(el("wifi-ssid").disabled, true, "wait for the next board's wireless baseline before accepting edits");
  form.initialize({ ssid: "", wifi_enabled: false, ble_enabled: false, ble_key_configured: false });
  assert.equal(el("wifi-status").textContent, "");
  assert.equal(el("wifi-password").value, "");
  assert.equal(el("wifi-password-label").hidden, false);
  assert.equal(el("wifi-progress").hidden, true);
  assert.equal(el("wifi-ssid").disabled, true);
});

test("Wi-Fi needs a tested network and Bluetooth needs a generated key", async context => {
  const { form, el } = formFixture(context);
  form.initialize({ ssid: "", wifi_enabled: false, ble_enabled: false,
    ble_key_configured: false, tcp_cli_enabled: false });
  for (const [radio, reason] of [["wifi", /test.*network/i]]) {
    el(`settings-${radio}`).checked = true;
    await el(`settings-${radio}`).fire("change");
    assert.match(form.saveBlockReason(), reason);
    assert.throws(() => form.request(), reason);
    el(`settings-${radio}`).checked = false;
    await el(`settings-${radio}`).fire("change");
    assert.equal(form.saveBlockReason(), null);
  }
  el("settings-ble").checked = true;
  await el("settings-ble").fire("change");
  assert.match(form.saveBlockReason(), /Generate a Bluetooth key/);
  await el("ble-generate").fire("click");
  assert.match(el("ble-key").value, /^[0-9a-f]{64}$/);
  assert.equal(form.saveBlockReason(), null);
  assert.equal(form.request().ble_enabled, true);
  assert.equal(form.request().ble_key, el("ble-key").value);
});

test("Bluetooth key generation, copy and reset never replace a saved key implicitly", async context => {
  const { form, el } = formFixture(context);
  form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: true, ble_key_configured: true });
  assert.equal(form.credentialActions().ble, "preserve");
  assert.equal(el("ble-key").value, "");
  assert.equal(el("ble-copy").disabled, true);
  await el("ble-generate").fire("click");
  const key = el("ble-key").value;
  assert.match(key, /^[0-9a-f]{64}$/);
  assert.equal(form.credentialActions().ble, "replace");
  assert.equal(form.request().ble_key, key);
  assert.doesNotMatch(form.saveIdentity(), new RegExp(key));

  const previous = Object.getOwnPropertyDescriptor(globalThis.navigator, "clipboard");
  let copied;
  Object.defineProperty(globalThis.navigator, "clipboard", { configurable: true, value: {
    writeText: async value => { copied = value; },
  } });
  context.after(() => {
    if (previous) Object.defineProperty(globalThis.navigator, "clipboard", previous);
    else delete globalThis.navigator.clipboard;
  });
  await el("ble-copy").fire("click");
  assert.equal(copied, key);
  assert.equal(el("ble-key-status").textContent, "Key copied.");
  globalThis.navigator.clipboard.writeText = async () => { throw new Error("denied"); };
  await el("ble-copy").fire("click");
  assert.match(el("ble-key-status").textContent, /Select and copy/);
  form.reset();
  assert.equal(el("ble-key").value, "");
  assert.equal(form.credentialActions().ble, "preserve");
});

test("test/clear/observe sequences preserve only enables backed by saved credentials and explicit disables",
  async context => {
    for (const saved of [false, true]) for (const disable of [false, true]) {
      await context.test(`saved=${saved}, disable=${disable}`, async context => {
        let cancellations = 0;
        const { form, el } = formFixture(context, { cancelTest: async () => { cancellations++; } });
        const baseline = { ssid: saved ? "saved" : "", wifi_enabled: saved, ble_enabled: false,
          ble_key_configured: false, tcp_cli_enabled: false };
        form.initialize(baseline);
        if (!saved) {
          el("settings-wifi").checked = true;
          await el("settings-wifi").fire("change");
        }
        el("wifi-ssid").value = "candidate";
        await el("wifi-ssid").fire("input");
        await el("wifi-connect").fire("click");
        if (disable) {
          el("settings-wifi").checked = false;
          await el("settings-wifi").fire("input");
          await el("settings-wifi").fire("change");
          await new Promise(resolve => setImmediate(resolve));
        } else await el("wifi-cancel").fire("click");
        for (let poll = 0; poll < 3; poll++) form.initialize(baseline);
        assert.equal(cancellations, 1);
        assert.equal(form.selectedRadios(Number(saved)), Number(saved && !disable));
        assert.equal(form.saveBlockReason(), null);
        const request = form.request();
        assert.equal(Object.hasOwn(request, "use_tested_wifi"), false);
        if (saved && disable) assert.equal(request.ssid, "");
        else assert.equal(Object.hasOwn(request, "ssid"), false);
      });
    }
  });

test("confirmation identity tracks tested-pair replacements without retaining credential bytes", async context => {
  let generation = 0;
  const { form, el } = formFixture(context, {
    test: async () => ({ remaining_seconds: 600, test_generation: ++generation,
      test_id: String(generation).repeat(32) }),
  });
  el("wifi-password").value = "private-passphrase";
  await el("wifi-password").fire("input");
  await el("wifi-connect").fire("click");
  const firstPair = form.saveIdentity();
  assert.equal(firstPair.includes("private-passphrase"), false);
  await el("wifi-connect").fire("click");
  assert.notEqual(form.saveIdentity(), firstPair);
});

test("failed conflict cleanup preserves drafts and requires explicit retry before discard", async context => {
  for (const uncertain of [false, true]) {
    await context.test(uncertain ? "unknown delivery" : "known refusal", async context => {
      let refusing = true;
      const error = uncertain ? new TypeError("reply lost") : new Error("storage busy");
      const { form, el } = formFixture(context, {
        cancelTest: async () => { if (refusing) throw error; },
      });
      await el("wifi-connect").fire("click");
      form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: false,
        ble_key_configured: true, tcp_cli_enabled: false });
      assert.equal(form.conflicted(), true);
      assert.equal(await form.discardEdits(), false);
      assert.equal(form.conflicted(), true);
      assert.equal(el("wifi-panel").hidden, false);
      assert.throws(() => form.request(), /configuration changed/);
      refusing = false;
      if (uncertain) {
        assert.equal(await form.clearTest(), false, "unknown cleanup must be reconciled, not replayed");
        form.cancelResolved(true);
      } else await el("wifi-cancel").fire("click");
      assert.equal(await form.discardEdits(), true);
      assert.equal(form.conflicted(), false);
    });
  }
});

test("only explicit radio edits can erase credentials; DOM synchronization never owns intent", async context => {
  const { form, el } = formFixture(context);
  form.initialize({ ssid: "saved", wifi_enabled: true, ble_enabled: true, ble_key_configured: true,
    tcp_cli_enabled: false });
  el("settings-wifi").checked = false;
  el("settings-ble").checked = false;
  assert.deepEqual(form.credentialActions(), { wifi: "preserve", ble: "preserve" });
  assert.equal(form.dirty(), false);
  assert.equal(form.request().wifi_enabled, true);
  assert.equal(form.request().ble_enabled, true);
  for (const radio of ["wifi", "ble"]) {
    await el(`settings-${radio}`).fire("change");
    assert.equal(form.radioEdited(radio), true);
    assert.equal(form.credentialActions()[radio], "erase");
  }
  assert.deepEqual(form.request(), { wifi_enabled: false, ble_enabled: false,
    ssid: "", password: "", ble_key: "", confirm_reboot: true });
  for (const radio of ["wifi", "ble"]) {
    el(`settings-${radio}`).checked = true;
    await el(`settings-${radio}`).fire("change");
    assert.equal(form.radioEdited(radio), false);
  }
  assert.deepEqual(form.credentialActions(), { wifi: "preserve", ble: "preserve" });
  assert.equal(form.dirty(), false);
});

test("credential requests use draft values rather than later DOM changes", async context => {
  const { form, el } = formFixture(context);
  el("wifi-ssid").value = "tested";
  await el("wifi-ssid").fire("input");
  el("wifi-password").value = "password";
  await el("wifi-password").fire("input");
  el("wifi-ssid").value = "dom-only";
  await el("wifi-connect").fire("click");
  assert.equal(form.request().ssid, "tested");
  assert.equal(Object.hasOwn(form.request(), "tcp_cli_enabled"), false, "ZephyrForge has no TCP CLI switch");
});

test("native input then change disables a tested pair with one cleanup and preserves the disable", async context => {
  const pending = deferred();
  let cancels = 0;
  const { form, el } = formFixture(context, {
    cancelTest: () => { cancels++; return pending.promise; },
  });
  await el("wifi-connect").fire("click");
  el("settings-wifi").checked = false;
  await el("settings-wifi").fire("input");
  await el("settings-wifi").fire("change");
  assert.equal(cancels, 1);
  assert.equal(form.inFlight(), true);
  pending.resolve();
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(el("settings-wifi").checked, false);
  assert.equal(form.inFlight(), false);
  assert.equal(form.request().ssid, "");
  assert.equal(form.request().password, "");
  assert.equal(Object.hasOwn(form.request(), "use_tested_wifi"), false);
});

test("failed replacement Wi-Fi testing invalidates the previous stage and blocks Save until known cleanup", async context => {
  let fails = false;
  const { form, el } = formFixture(context, {
    test: async () => {
      if (fails) throw new Error("access point refused");
      return { ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) };
    },
  });
  await el("wifi-connect").fire("click");
  assert.equal(form.saveBlockReason(), null);
  fails = true;
  await el("wifi-connect").fire("click");
  assert.equal(form.dirty(), true);
  assert.notEqual(form.saveBlockReason(), null);
  assert.throws(() => form.request(), /Test the connection again or clear/);
  await el("wifi-cancel").fire("click");
  assert.equal(form.saveBlockReason(), null);
  assert.equal(form.dirty(), false);
});

test("reset fences wireless continuations, including errors", async context => {
  for (const operation of ["scan", "cancel", "test"]) {
    for (const succeeds of [true, false]) {
      await context.test(`${operation}: late ${succeeds ? "success" : "failure"}`, async context => {
        const pending = deferred();
        const { form, el } = formFixture(context, {
          scan: () => pending.promise, cancelTest: () => pending.promise,
          ...(operation === "test" ? { test: () => pending.promise } : {}),
        });
        if (operation === "cancel") await el("wifi-connect").fire("click");
        const work = el({ scan: "wifi-scan", cancel: "wifi-cancel", test: "wifi-connect" }[operation]).fire("click");
        form.reset();
        form.initialize({ ssid: "saved", tcp_cli_enabled: false });
        el("wifi-status").textContent = "Current board";
        el("wifi-panel").hidden = false;
        if (succeeds) pending.resolve(operation === "scan" ? [{ ssid: "old", ssid_hex: "6f6c64" }]
          : { ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) });
        else pending.reject(new Error("old board error"));
        await work;
        assert.equal(el("wifi-status").textContent, "Current board");
        assert.equal(el("wifi-networks").children.length, 0);
        assert.equal(el("wifi-panel").hidden, false);
        assert.equal(form.operationBusy(), false);
        assert.equal(form.saveBlockReason(), null);
      });
    }
  }
});

test("snapshot initialization preserves drafts and reset admits the next board", async context => {
  const { form, el } = formFixture(context);
  el("wifi-ssid").value = "edited network";
  await el("wifi-ssid").fire("input");
  form.initialize({ ssid: "poll must not overwrite edits", tcp_cli_enabled: false });
  assert.equal(el("wifi-ssid").value, "edited network");
  assert.notEqual(form.saveBlockReason(), null);
  form.reset();
  form.initialize({ ssid: "current board", wifi_enabled: true, tcp_cli_enabled: false });
  assert.equal(el("wifi-ssid").value, "current board");
  assert.equal(form.saveBlockReason(), null);
  await el("wifi-connect").fire("click");
  const staged = form.request();
  form.initialize({ ssid: "current board", wifi_enabled: true, tcp_cli_enabled: false, wifi_state: "connected" });
  assert.notEqual(form.saveBlockReason(), null, "an older saved-network observation cannot authorize a staged pair");
  assert.match(form.saveBlockReason(), /Waiting.*tested pair/);
  form.initialize({ ssid: "current board", wifi_enabled: true, tcp_cli_enabled: false, test_generation: 1,
    pair_tested: true, ssid_staged: true, password_staged: true });
  assert.deepEqual(form.request(), staged);
});

test("clean wireless settings follow authoritative configuration rather than the first poll forever", async context => {
  const { form, el } = formFixture(context);
  const fresh = { ssid: "new network", ssid_hex: "6e6577", wifi_enabled: true,
    ble_enabled: false, ble_key_configured: false, tcp_cli_enabled: false };
  form.initialize({ ...fresh, stale: true });
  assert.equal(el("wifi-ssid").value, "saved", "stale facts cannot replace the baseline");
  form.initialize(fresh);
  assert.equal(el("wifi-ssid").value, fresh.ssid);
  assert.equal(form.dirty(), false);
  const request = form.request();
  assert.equal(Object.hasOwn(request, "tcp_cli_enabled"), false);
  assert.equal(Object.hasOwn(request, "ssid"), false);
  assert.equal(Object.hasOwn(request, "ssid_hex"), false);
});

test("configuration changes conflict with drafts without overwriting them or treating live telemetry as configuration",
  async context => {
    for (const draft of ["wifi-input", "wifi-stage", "radio"]) {
      await context.test(draft, async context => {
        const { form, el } = formFixture(context);
        const baseline = { ssid: "saved", ssid_hex: "7361766564", wifi_enabled: true,
          ble_enabled: false, ble_key_configured: true, tcp_cli_enabled: false };
        form.initialize(baseline);
        if (draft === "wifi-input") {
          el("wifi-ssid").value = "draft";
          el("wifi-password").value = "password";
          await el("wifi-ssid").fire("input");
        } else if (draft === "wifi-stage") await el("wifi-connect").fire("click");
        else {
          el("settings-ble").checked = true;
          await el("settings-ble").fire("change");
        }
        const values = ["wifi-ssid", "wifi-password", "settings-ble"]
          .map(id => el(id).value);
        form.initialize({ ...baseline, ipv4: "192.0.2.2", wifi_state: "connected", scan_generation: 8 });
        assert.doesNotMatch(form.saveBlockReason() ?? "", /configuration changed/);
        form.initialize({ ...baseline, ble_key_configured: false });
        assert.deepEqual(["wifi-ssid", "wifi-password", "settings-ble"]
          .map(id => el(id).value), values);
        assert.match(form.saveBlockReason(), /configuration changed.*Discard wireless edits/);
        assert.notEqual(form.saveBlockReason(), null);
        assert.throws(() => form.request(), /configuration changed/);
        assert.equal(await form.discardEdits(), true);
        form.initialize({ ...baseline, ble_key_configured: false });
        assert.equal(form.saveBlockReason(), null);
      });
    }
  });

test("Wi-Fi expiry notifies Save eligibility once and stops its countdown", async context => {
  let now = 0, wall = 0, changes = 0;
  const ticks = new Map();
  let timer = 0;
  context.mock.method(Date, "now", () => wall);
  context.mock.method(performance, "now", () => now);
  context.mock.method(globalThis, "setInterval", callback => { ticks.set(++timer, callback); return timer; });
  context.mock.method(globalThis, "clearInterval", id => ticks.delete(id));
  const { form, el } = formFixture(context, {
    changed: () => changes++,
    test: async () => ({ ipv4: "192.0.2.1", remaining_seconds: 1, test_generation: 1, test_id: "a".repeat(32) }),
  });
  await el("wifi-connect").fire("click");
  assert.equal(form.saveBlockReason(), null);
  const before = changes;
  wall = 3600000;
  now = 999;
  for (const tick of ticks.values()) tick();
  assert.equal(form.saveBlockReason(), null, "wall-clock changes cannot expire the stage");
  assert.equal(changes, before);
  wall = -3600000;
  now = 1000;
  for (const tick of ticks.values()) tick();
  assert.notEqual(form.saveBlockReason(), null);
  assert.equal(changes, before + 1);
  assert.equal(ticks.size, 0);
  assert.notEqual(form.saveBlockReason(), null, "a backward clock change cannot extend the stage");
});

test("candidate mismatches are recoverable while saved-configuration changes still require explicit reload",
  async context => {
  const baseline = { ssid: "saved", ssid_hex: "7361766564", wifi_enabled: true,
    ble_enabled: false, ble_key_configured: false, tcp_cli_enabled: false };
  const candidate = { ...baseline, ssid: "different", ssid_hex: "646966666572656e74",
    test_generation: 255, pair_tested: true, ssid_staged: true, password_staged: true, wifi_state: "test_joined" };
  for (const changes of [{}, { test_generation: 1 }, { pair_tested: false }, { ssid_staged: false },
    { password_staged: false }, { ssid_hex: "666f726569676e" },
    { ble_enabled: true }, { wifi_enabled: false }, { ble_key_configured: true }, { stale: true }]) {
    await context.test(JSON.stringify(changes), async context => {
      const { form, el } = formFixture(context, {
        test: async () => ({ ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: 255, test_id: "a".repeat(32) }),
      });
      form.initialize(baseline);
      el("wifi-ssid").value = candidate.ssid;
      await el("wifi-ssid").fire("input");
      await el("wifi-connect").fire("click");
      form.initialize({ ...candidate, ...changes });
      const accepted = !Object.keys(changes).length || changes.stale === true;
      assert.equal((form.saveBlockReason() === null), accepted);
      assert.equal(form.dirty(), true);
      assert.equal(el("wifi-ssid").value, candidate.ssid, "conflicts must not erase the local draft");
      if (accepted) assert.equal(form.request().ssid, candidate.ssid);
      else if (Object.keys(changes).some(field =>
        ["ble_enabled", "wifi_enabled", "ble_key_configured"].includes(field)))
        assert.match(form.saveBlockReason(), /configuration changed.*Discard wireless edits/);
      else {
        assert.match(form.saveBlockReason(), /Waiting.*tested pair/);
        form.initialize(candidate);
        assert.equal(form.saveBlockReason(), null, "a matching newer observation clears the recoverable gate");
      }
    });
  }
});

test("a failed new-network candidate stays cleanup-blocked without creating a permanent saved-configuration conflict",
  async context => {
    const { form, el } = formFixture(context, {
      test: async () => { throw new Error("password rejected"); },
    });
    const baseline = { ssid: "saved", ssid_hex: "7361766564", wifi_enabled: true,
      ble_enabled: false, ble_key_configured: false, tcp_cli_enabled: false };
    form.initialize(baseline);
    el("wifi-ssid").value = "different";
    await el("wifi-ssid").fire("input");
    await el("wifi-connect").fire("click");
    form.initialize({ ...baseline, ssid: "different", ssid_hex: "646966666572656e74",
      test_generation: 1, pair_tested: false, ssid_staged: true, password_staged: true,
      wifi_state: "test_failed", wifi_state_id: 6 });
    assert.notEqual(form.saveBlockReason(), null, "a failed candidate can never authorize Save");
    assert.match(form.saveBlockReason(), /Test the connection again or clear/);
    await el("wifi-cancel").fire("click");
    form.initialize({ ...baseline, test_generation: 1, pair_tested: false,
      ssid_staged: false, password_staged: false, wifi_state: "connected" });
    assert.equal(form.saveBlockReason(), null, "known cleanup restores the saved baseline without a reload");
    assert.equal(Object.hasOwn(form.request(), "ssid_hex"), false);
  });

test("connection-test progress uses monotonic elapsed time despite wall-clock changes", async context => {
  let now = 0, wall = 0;
  const ticks = new Map();
  let timer = 0;
  context.mock.method(performance, "now", () => now);
  context.mock.method(Date, "now", () => wall);
  context.mock.method(globalThis, "setInterval", callback => { ticks.set(++timer, callback); return timer; });
  context.mock.method(globalThis, "clearInterval", id => ticks.delete(id));
  const pending = deferred();
  let reportPhase;
  const { el } = formFixture(context, { test: (_, progress) => { reportPhase = progress; return pending.promise; } });
  const work = el("wifi-connect").fire("click");
  const startAnnouncement = el("wifi-status").textContent;
  wall = 3600000;
  now = 2000;
  for (const tick of ticks.values()) tick();
  assert.match(el("wifi-progress").textContent, /2s \(up to 30s\)/);
  assert.equal(el("wifi-status").textContent, startAnnouncement);
  reportPhase("Association");
  assert.match(el("wifi-status").textContent, /Association/);
  wall = -3600000;
  now = 30000;
  for (const tick of ticks.values()) tick();
  assert.match(el("wifi-progress").textContent, /30s; waiting for the final result/);
  assert.match(el("wifi-status").textContent, /still waiting for the final result/);
  pending.resolve({ ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) });
  await work;
  assert.equal(el("wifi-progress").hidden, true);
});

test("scan dialog selects networks and manual entry preserves the selected draft", async context => {
  const { form, el } = formFixture(context, {
    scan: async () => [{ ssid: "one", ssid_hex: "6f6e65" }, { ssid: "two", ssid_hex: "74776f" }],
  });
  await el("wifi-scan").fire("click");
  assert.equal(el("wifi-scan-dialog").open, true);
  const [one, two] = el("wifi-networks").children;
  await one.fire("click");
  assert.equal(el("wifi-scan-dialog").open, false);
  assert.equal(one.attributes["aria-pressed"], "true");
  assert.equal(two.attributes["aria-pressed"], "false");
  await two.fire("click");
  assert.equal(one.attributes["aria-pressed"], "false");
  assert.equal(two.attributes["aria-pressed"], "true");
  await el("wifi-other").fire("click");
  assert.equal(el("wifi-ssid").value, "two");
  assert.equal(el("wifi-password-label").hidden, false);
  assert.notEqual(form.saveBlockReason(), null);
});

test("Bluetooth status is independent of legacy keys; unavailable reports stay distinct", () => {
  const previous = globalThis.document;
  const elements = new Map();
  globalThis.document = { querySelector(selector) {
    if (!elements.has(selector)) elements.set(selector, {});
    return elements.get(selector);
  } };
  const snapshot = { connected: true, hardware: { capabilities: 128, serial_number: "AB" }, wireless: {
    wifi_enabled: true, ssid: "saved", wifi_state: "failed", ble_enabled: true, ble_state: "off",
    ble_key_configured: false, restart_required: false,
  } };
  try {
    renderWirelessStatus(snapshot);
    assert.equal(elements.get("#ble-state").textContent, "ZephyrForge-AB (off)");
    assert.doesNotMatch(elements.get("#wifi-state").textContent, /key/);
    renderWirelessStatus({ ...snapshot, wireless: { ...snapshot.wireless, ble_key_configured: true } });
    assert.equal(elements.get("#ble-state").textContent, "ZephyrForge-AB (off)");
    renderWirelessStatus({ ...snapshot, connected: false });
    assert.equal(elements.get("#wifi-state").textContent, "--");
    renderWirelessStatus({ ...snapshot, wireless_error: "Read failed" });
    assert.equal(elements.get("#wifi-state").textContent, "Unavailable");
    assert.equal(elements.get("#wifi-state").title, "Read failed");
  } finally { globalThis.document = previous; }
});

test("radio choices follow credentials and expired test credentials block saving", async context => {
  const previous = globalThis.document;
  const elements = new Map();
  const el = id => {
    if (!elements.has(id)) elements.set(id, {
      value: "", children: [], handlers: {},
      label: { hidden: true, toggleAttribute(name, hidden) { this[name] = hidden; } },
      closest() { return this.label; },
      options: ["0", "1", "configure"].map(value => ({ value })),
      addEventListener(event, callback) { this.handlers[event] = callback; },
      replaceChildren() {}, close() {}, showModal() {},
    });

    return elements.get(id);
  };
  globalThis.document = { querySelector: selector => el(selector.slice(1)) };
  let now = 100;
  const previousCrypto = Object.getOwnPropertyDescriptor(globalThis, "crypto");
  context.mock.method(performance, "now", () => now);
  const status = { ssid: "saved", wifi_enabled: true, tcp_cli_enabled: false,
    ble_key_configured: false };
  let supported = true, ready = true;
  try {
    el("settings-wifi").checked = true;
    el("settings-ble").checked = false;
    const form = bindWirelessForm({ ready: () => ready, supported: () => supported,
      test: async () => ({ ipv4: "192.168.1.2", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) }),
      cancelTest: async () => {} });
    form.initialize(status);
    assert.equal(form.dirty(), false);
    assert.equal(form.hasDraftEdits(), false);
    assert.equal(Object.hasOwn(form.request(), "tcp_cli_enabled"), false);
    const bleOn = () => el("settings-ble").options.find(option => option.value === "1");
    assert.equal(Boolean(bleOn().disabled), false, "Bluetooth does not need a key");
    assert.equal(Object.hasOwn(form.request(), "tcp_cli_auth_required"), false);
    el("settings-ble").checked = false;
    form.update();
    ready = false;
    form.update();
    ready = true;
    form.update();
    const wasDirty = form.dirty();
    el("wifi-ssid").value = "tested";
    el("wifi-ssid").handlers.input();
    assert.equal(form.dirty(), wasDirty, "an untested SSID does not change save eligibility");
    assert.equal(form.hasDraftEdits(), true, "an untested SSID is still a local draft");
    await el("wifi-connect").handlers.click();
    assert.equal(form.request().use_tested_wifi, true);
    assert.equal(form.saveBlockReason(), null);
    el("wifi-ssid").value = "edited-network";
    el("wifi-ssid").handlers.input();
    assert.notEqual(form.saveBlockReason(), null);
    assert.throws(() => form.request(), /test the connection again/);
    el("wifi-password").value = "new-passphrase";
    el("wifi-password").handlers.input();
    assert.notEqual(form.saveBlockReason(), null);
    await el("wifi-connect").handlers.click();
    assert.equal(form.request().ssid, "edited-network");
    assert.equal(form.request().use_tested_wifi, true);
    assert.match(el("wireless-summary").textContent, /tested and ready to save/);
    const successMessage = el("wireless-summary").textContent;
    const initialCountdown = el("wireless-countdown").textContent;
    now += 2000;
    form.update();
    assert.equal(el("wireless-summary").textContent, successMessage);
    assert.notEqual(el("wireless-countdown").textContent, initialCountdown);
    now += 538000;
    form.update();
    assert.match(el("wireless-summary").textContent, /expires in less than one minute/);
    now += 60000;
    form.update();
    assert.notEqual(form.saveBlockReason(), null);
    assert.throws(() => form.request(), /expired/);
    assert.match(el("wireless-summary").textContent, /expired/);
    el("settings-wifi").checked = false;
    el("settings-wifi").handlers.change();
    await new Promise(resolve => setImmediate(resolve));
    form.update();
    assert.equal(form.saveBlockReason(), null, "expired credentials do not prevent disabling Wi-Fi");
    const disabled = form.request();
    assert.equal(disabled.wifi_enabled, false);
    assert.equal(disabled.password, "");
    assert.equal(disabled.ssid, "");
    assert.equal(Object.hasOwn(disabled, "use_tested_wifi"), false);
    assert.equal(el("wireless-summary").hidden, true);
    form.reset();
    form.update();
    supported = false;
    form.update();
    assert.equal(el("wifi-panel").hidden, true, "non-wireless boards hide wireless configuration");
  } finally {
    globalThis.document = previous;
    if (previousCrypto) Object.defineProperty(globalThis, "crypto", previousCrypto);
    else delete globalThis.crypto;
  }
});

test("scanned opaque SSIDs retain their bytes through testing and saving; manual edits use UTF-8", async () => {
  const previous = globalThis.document;
  const elements = new Map();
  const node = () => ({
    value: "", children: [], handlers: {}, dataset: {}, setAttribute() {},
    options: ["0", "1", "configure"].map(value => ({ value })),
    label: { toggleAttribute() {} }, closest() { return this.label; },
    addEventListener(event, callback) { this.handlers[event] = callback; },
    replaceChildren(...children) { this.children = children; },
    append(...children) { this.children.push(...children); },
    showModal() { this.open = true; }, close() { this.open = false; }, focus() {},
  });
  const el = id => {
    if (!elements.has(id)) elements.set(id, node());
    return elements.get(id);
  };
  globalThis.document = { querySelector: selector => el(selector.slice(1)), createElement: node };
  const requests = [];
  let form;
  try {
    el("settings-wifi").checked = true;
    el("settings-ble").checked = false;
    form = bindWirelessForm({
      ready: () => true, supported: () => true,
      scan: async () => [{ ssid: "\\xFF\\x00", ssid_hex: "ff00", rssi: -30, secured: false }],
      test: async request => {
        requests.push(request);
        return { ipv4: "192.0.2.1", remaining_seconds: 600, test_generation: requests.length,
          test_id: "a".repeat(32) };
      },
      cancelTest: async () => {},
    });
    form.initialize({ ssid: "saved", ssid_hex: "7361766564", wifi_enabled: true, tcp_cli_enabled: false });
    await el("wifi-scan").handlers.click();
    el("wifi-networks").children[0].handlers.click();
    await el("wifi-connect").handlers.click();
    assert.equal(requests[0].ssid_hex, "ff00");
    assert.equal(form.request().ssid_hex, "ff00");
    assert.equal(form.request().use_tested_wifi, true);
    el("wifi-ssid").value = "manual";
    el("wifi-ssid").handlers.input();
    await el("wifi-connect").handlers.click();
    assert.equal(Object.hasOwn(requests[1], "ssid_hex"), false);
    assert.equal(Object.hasOwn(form.request(), "ssid_hex"), false);
  } finally {
    form?.reset();
    globalThis.document = previous;
  }
});

test("failed temporary Wi-Fi cancellation retains the stage and permits a safe retry", async () => {
  const previous = globalThis.document;
  const elements = new Map();
  const el = id => {
    if (!elements.has(id)) elements.set(id, {
      value: id === "settings-wifi" ? "1" : "", textContent: "", children: [], handlers: {},
      options: ["0", "1", "configure"].map(value => ({ value })),
      label: { hidden: false, toggleAttribute(name, hidden) { this[name] = hidden; } },
      closest() { return this.label; },
      addEventListener(event, callback) { this.handlers[event] = callback; },
      replaceChildren(...children) { this.children = children; },
      append(...children) { this.children.push(...children); },
      showModal() { this.open = true; },
      close() { this.open = false; },
    });
    return elements.get(id);
  };
  globalThis.document = {
    querySelector: selector => el(selector.slice(1)),
    createElement: () => ({ children: [], append(...children) { this.children.push(...children); } }),
  };
  let cancelCalls = 0;
  let cancelFailure = "busy";
  let testFailure = false;
  try {
    const form = bindWirelessForm({
      scan: async () => [],
      test: async () => {
        if (testFailure) throw new Error("test could not connect");
        return { ipv4: "192.168.1.2", remaining_seconds: 600, test_generation: 1, test_id: "a".repeat(32) };
      },
      cancelTest: async () => {
        cancelCalls++;
        if (cancelFailure === "busy") throw new Error("device is busy");
        if (cancelFailure === "timeout") throw new DOMException("request timed out", "TimeoutError");
      },
      ready: () => true,
      supported: () => true,
    });
    form.initialize({ ssid: "saved", wifi_enabled: true, ble_key_configured: false });
    el("wifi-ssid").value = "tested-network";
    el("wifi-ssid").handlers.input();
    await el("wifi-connect").handlers.click();
    el("wifi-panel").hidden = false;
    await el("wifi-cancel").handlers.click();

    assert.equal(cancelCalls, 1);
    assert.equal(el("wifi-panel").hidden, false, "keep the panel open when cleanup fails");
    assert.equal(el("wifi-cancel").textContent, "Retry clearing test");
    assert.match(el("wifi-status").textContent, /device is busy/);
    assert.match(el("wireless-summary").textContent, /Retry clearing test/);
    assert.notEqual(form.saveBlockReason(), null);
    assert.equal(form.operationBusy(), true, "board selection stays locked until temporary credentials are cleared");
    assert.equal(el("wifi-connect").disabled, true, "block another wireless operation until cleanup succeeds");
    assert.throws(() => form.request(), /Clear the temporary Wi-Fi test/);

    cancelFailure = "";
    await el("wifi-cancel").handlers.click();
    assert.equal(cancelCalls, 2);
    assert.equal(el("wifi-panel").hidden, false);
    assert.equal(form.saveBlockReason(), null);
    assert.equal(Object.hasOwn(form.request(), "use_tested_wifi"), false);
    assert.equal(el("wireless-summary").hidden, true);

    testFailure = true;
    el("wifi-ssid").value = "failed-network";
    el("wifi-ssid").handlers.input();
    await el("wifi-connect").handlers.click();
    el("wifi-panel").hidden = false;
    await el("wifi-cancel").handlers.click();
    assert.equal(cancelCalls, 3, "failed tests still leave candidates that require explicit discard");
    assert.equal(el("wifi-panel").hidden, false);

    testFailure = false;
    el("wifi-ssid").value = "second-network";
    el("wifi-ssid").handlers.input();
    await el("wifi-connect").handlers.click();
    el("wifi-panel").hidden = false;
    cancelFailure = "timeout";
    await el("wifi-cancel").handlers.click();
    assert.equal(form.operationBusy(), true, "unknown cleanup outcomes keep board operations locked");
    assert.match(el("wireless-summary").textContent, /Use Re-sync.*reconnect the board and reload the dashboard/);
    assert.equal(el("wifi-panel").hidden, false);
    form.reset();
  } finally {
    globalThis.document = previous;
  }
});
