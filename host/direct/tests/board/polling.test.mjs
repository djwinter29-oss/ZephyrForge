// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { OP } from "../../web/js/protocol/constants.mjs";
import { describe } from "../../web/js/ui/messages.mjs";
import {
  telemetry, storage, fakeConnection, emit, attachDevice, says,
} from "../support/fixtures.mjs";
import {
  ReportReceipts, wirelessLifecycleOutcome, wirelessPollIntervalMs,
} from "../../web/js/board/polling.mjs";
import { status } from "../support/wireless.mjs";

test("first wireless poll is immediate and subsequent polls respect the interval", async () => {
  let now = 0;
  const { client, reads } = fakeConnection({ now: () => now, wirelessPolling: true });
  try {
    await client.connect();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(reads.filter(id => id === 12).length, 1, "the first report is read at clock zero");
    assert.equal(client.state.freshness[12], "fresh");
    now = 1999;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(reads.filter(id => id === 12).length, 1, "a poll within the interval does not reread");
    now = 2000;
    client.pollWireless();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(reads.filter(id => id === 12).length, 2, "the next poll runs at the interval");
    await client.disconnect();
    await client.connect();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(reads.filter(id => id === 12).length, 3, "reconnecting immediately reads the new session");
  } finally { client.dispose(); }
});

test("freshness is independent, exact at deadlines, and clears caches on disconnect/reconnect", async () => {
  let now = 0;
  const { client, device, hid } = fakeConnection({ now: () => now });
  await client.connect();
  assert.equal(client.state.freshness[3], "unavailable");
  emit(device, 3, telemetry()); emit(device, 10, storage());
  assert.equal(client.state.freshness[11], "unavailable", "benchmark is unavailable without its capability");
  assert.ok(client.polling.receipts.timer, "fresh reports schedule the next expiry instead of polling");
  now = 749; client.expireReports();
  assert.ok(client.state.runtime);
  now = 750; client.expireReports();
  assert.equal(client.state.runtime, null);
  assert.equal(client.state.freshness[3], "stale");
  assert.ok(client.state.memory);
  now = 1499; client.expireReports();
  assert.ok(client.state.memory);
  now = 1500; client.expireReports();
  assert.equal(client.state.memory, null);
  assert.equal(client.state.freshness[10], "stale");
  emit(device, 3, telemetry());
  assert.equal(client.state.freshness[3], "fresh");
  const invalid = telemetry(); invalid[0] = 2;
  now = 2000; emit(device, 3, invalid);
  now = 2250; client.expireReports();
  assert.equal(client.state.runtime, null, "invalid reports never refresh receipt time");
  emit(device, 3, telemetry()); client.expireReports(true);
  assert.equal(client.state.runtime, null);
  hid.dispatchEvent(Object.assign(new Event("disconnect"), { device }));
  assert.equal(client.polling.receipts.timer, null);
  for (const field of ["hardware", "settings", "runtime", "memory"]) {
    assert.equal(client.state[field], null, field);
  }
  await attachDevice(client, device);
  assert.equal(client.state.freshness[10], "unavailable");
  assert.equal(client.state.memory, null);
  await client.disconnect();
});

test("Report12 freshness uses active500ms/idle2s and invalid reads never refresh the receipt", async () => {
  let now = 0;
  const setup = fakeConnection({ now: () => now });
  await setup.client.connect();
  let current = status();
  const read = setup.device.receiveFeatureReport;
  setup.device.receiveFeatureReport = async id => id === 12 ? current : read(id);
  await setup.client.readWireless();
  now = 5999; setup.client.expireReports(); assert.ok(setup.client.state.wireless);
  now = 6000; setup.client.expireReports(); assert.equal(setup.client.state.wireless, null);
  current = status({ state: 4, flags: 48, testGeneration: 1 });
  await setup.client.readWireless();
  assert.equal(wirelessPollIntervalMs(setup.client.state.wireless), 500);
  current = new Uint8Array(53);
  now = 7499; await assert.rejects(setup.client.readWireless());
  setup.client.expireReports(); assert.ok(setup.client.state.wireless);
  now = 7500; setup.client.expireReports(); assert.equal(setup.client.state.wireless, null);
  await setup.client.disconnect();
});

test("wirelessLifecycleOutcome reads one Feature 12 snapshot against the accepted generation", () => {
  const scan = { operation: OP.SCAN, generation: 4 };
  assert.equal(wirelessLifecycleOutcome({ scan_generation: 4, scan_state: 1 }, scan), null);
  assert.equal(wirelessLifecycleOutcome({ scan_generation: 4, scan_state: 2 }, scan).kind, "completed");
  const failed = wirelessLifecycleOutcome({ scan_generation: 4, scan_state: 3 }, scan);
  assert.deepEqual([failed.kind, describe(failed.error)], ["failed", "Wireless scan failed"]);
  assert.throws(() => wirelessLifecycleOutcome({ scan_generation: 5, scan_state: 2 }, scan),
    says(/generation changed/));
  const wifiTest = { operation: OP.TEST_WIFI, generation: 2 };
  assert.equal(wirelessLifecycleOutcome({ test_generation: 2, state: 5, pair_tested: true }, wifiTest).result
    .remaining_seconds, null);
  assert.ok(says(/^Password rejected$/)(
    wirelessLifecycleOutcome({ test_generation: 2, state: 6, detail: 3 }, wifiTest).error));
});

test("invalidate publishes all listed reports stale in one event and ignores an empty list", async () => {
  const { client, device } = fakeConnection({ capabilities: 0xb6 });
  await client.connect();
  emit(device, 3, telemetry()); emit(device, 10, storage());
  let dispatches = 0;
  const unsubscribe = client.store.subscribe(() => { dispatches++; });
  try {
    client.polling.invalidate([]);
    client.polling.invalidate();
    assert.equal(dispatches, 0);
    client.polling.invalidate([3, 10]);
    assert.equal(dispatches, 1);
    assert.equal(client.state.freshness[3], "stale");
    assert.equal(client.state.freshness[10], "stale");
    assert.equal(client.state.runtime, null);
    assert.equal(client.state.memory, null);
    assert.equal(client.polling.receipts.size, 0);
  } finally { unsubscribe(); }
  await client.disconnect();
});

test("report receipts expire each snapshot after its own lifetime and on suspend", () => {
  let now = 0;
  const receipts = new ReportReceipts(globalThis, () => now, () => null);
  receipts.record(3);
  receipts.record(10);
  now = 800;
  assert.deepEqual(receipts.expire({ 3: "fresh", 10: "fresh" }),
    { runtime: null, freshness: { 3: "stale", 10: "fresh" } });
  assert.equal(receipts.expire({ 10: "fresh" }), null, "storage outlives telemetry");
  assert.equal(receipts.expire({ 10: "fresh" }, true).freshness[10], "stale", "suspend expires everything");
  assert.equal(receipts.size, 0);
});
