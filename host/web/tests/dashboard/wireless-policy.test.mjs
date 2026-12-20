// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import {
  editWirelessRadio, wirelessCredentialActions, wirelessDirty, wirelessSaveBlockReason,
  wirelessSaveIdentity, wirelessSaveRequest, wirelessSelectedRadios,
} from "../../src/js/dashboard/wireless-policy.mjs";

const state = overrides => ({
  status: { ssid: "saved", wifi_enabled: true, ble_enabled: true, ble_key_configured: true },
  draft: {},
  ssid: "",
  password: "",
  bleKey: null,
  configurationConflict: false,
  foreignStage: false,
  awaitingPair: false,
  wifiStage: null,
  wifiAttempt: null,
  selectedSsidHex: null,
  wifiEdited: false,
  keyDirty: false,
  keyNeedsRegeneration: false,
  keyRevision: 0,
  busy: false,
  wifiCanceling: false,
  wifiCancelError: null,
  cleanupRequired: false,
  remainingTestSeconds: 0,
  ...overrides,
});

test("radio edits are immutable and remove intent when restored to the saved value", () => {
  const baseline = {};
  const disabled = editWirelessRadio(baseline, { wifi_enabled: true }, "wifi", false);
  assert.deepEqual(baseline, {});
  assert.deepEqual(disabled, { wifi: false });
  assert.deepEqual(editWirelessRadio(disabled, { wifi_enabled: true }, "wifi", true), {});
});

test("credential policy emits erase actions only for explicitly disabled configured radios", () => {
  const edited = { wifi: false, ble: true };
  const next = state({ draft: edited });
  assert.deepEqual(wirelessCredentialActions(next), { wifi: "erase", ble: "preserve" });
  assert.equal(wirelessDirty(next), true);
  assert.deepEqual(wirelessSaveRequest(next), {
    wifi_enabled: false, ble_enabled: true, confirm_reboot: true, ssid: "", password: "",
  });
  assert.deepEqual(wirelessCredentialActions(state({ draft: { wifi: true } })), {
    wifi: "preserve", ble: "preserve",
  });
});

test("tested-pair freshness and conflicts block serialization before credentials are emitted", () => {
  const tested = { ssid: "candidate", ssid_hex: "63616e646964617465", use_tested_wifi: true,
    tested_at: 0, remaining_seconds: 10, test_generation: 3, test_id: "a".repeat(32) };
  const valid = state({ wifiStage: tested, draft: { wifi: true }, remainingTestSeconds: 1 });
  assert.equal(wirelessSaveBlockReason(valid), null);
  assert.deepEqual(wirelessSaveRequest(valid), {
    wifi_enabled: true, ble_enabled: true, confirm_reboot: true, ssid: "candidate",
    ssid_hex: "63616e646964617465", use_tested_wifi: true, test_generation: 3, test_id: "a".repeat(32),
  });
  assert.match(wirelessSaveBlockReason({ ...valid, remainingTestSeconds: 0 }), /expired/);
  assert.match(wirelessSaveBlockReason({ ...valid, configurationConflict: true }), /changed on the board/);
});

test("Bluetooth key changes are explicit and confirmation identities exclude key material", () => {
  const baseline = state();
  const changed = state({ draft: { ble: false } });
  assert.equal(wirelessCredentialActions(changed).ble, "erase");
  assert.equal(wirelessSaveRequest(changed).ble_key, "");
  const enabled = state({ status: { ssid: "saved", ble_enabled: false }, draft: { ble: true } });
  assert.match(wirelessSaveBlockReason(enabled), /Generate a Bluetooth key/);
  const key = "a".repeat(64);
  const replacement = { ...enabled, bleKey: key, keyRevision: 1 };
  assert.equal(wirelessSaveBlockReason(replacement), null);
  assert.equal(wirelessSaveRequest(replacement).ble_key, key);
  assert.doesNotMatch(wirelessSaveIdentity(replacement), /a{64}/);
  assert.notEqual(wirelessSaveIdentity(replacement), wirelessSaveIdentity({ ...replacement, keyRevision: 2 }));
  assert.equal(Object.hasOwn(wirelessSaveRequest(baseline), "ble_key"), false);
  assert.equal(typeof wirelessSaveIdentity(baseline), "string");
  assert.equal(wirelessSelectedRadios(state({ draft: { wifi: false, ble: true } }), 3), 2);
});
