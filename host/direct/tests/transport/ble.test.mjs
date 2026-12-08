// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { createHmac, webcrypto } from "node:crypto";
import { describe } from "../../web/js/ui/messages.mjs";
import { BleTransport, BLE_SERVICE } from "../../web/js/transport/ble.mjs";
import { BoardSession } from "../../web/js/board/session.mjs";
import { CAP, OP } from "../../web/js/protocol/constants.mjs";
import { buildControlRequest } from "../../web/js/protocol/codec.mjs";
import { REASON } from "../../web/js/state/errors.mjs";
import {
  fakeConnection, storage, identity, config, telemetry, result, patchState, says, memoryInventory,
} from "../support/fixtures.mjs";
import { status } from "../support/wireless.mjs";

test("BLE discovers only management and HMACs exact restricted9byte control requests", async () => {
  const previous = Object.getOwnPropertyDescriptor(globalThis, "crypto");
  Object.defineProperty(globalThis, "crypto", { configurable: true, value: webcrypto });
  const setup = fakeConnection();
  const writes = [], requested = [], requestedServices = [], discoveryOrder = [];
  const nonce = Uint8Array.from({ length: 16 }, (_, index) => index);
  const benchmark = new Uint8Array(32); benchmark[0] = 1;
  const ble = new EventTarget();
  const values = { 1: identity(), 2: config(), 3: telemetry(), 10: storage(), 11: benchmark,
    12: status(), 13: memoryInventory(), 256: nonce };
  values[1][16] = 1;
  ble.gatt = { connected: false,
    async connect() {
      this.connected = true;
      return { async getPrimaryService(uuid) {
        if (uuid === 0x1801) {
          throw new DOMException("Generic Attribute discovery disconnects this host.", "NetworkError");
        }
        assert.equal(uuid, BLE_SERVICE);
        discoveryOrder.push("zephyrforge_service_discovery");
        return { async getCharacteristic(uuid) {
          assert.match(uuid, /^ef5c[0-9a-f]{4}-7c91-4d70-8b32-6e856443f502$/);
          const id = parseInt(uuid.slice(4, 8), 16); requested.push(id);
          return {
            async readValue() {
              const request = writes.findLast(([id]) => id === 20)?.[1];
              const bytes = id === 20 ? result(request[1], request[2]).slice(0, 9) : values[id];
              if (id === 20 && request[2] === 5) bytes.set(request.slice(4, 8), 5);
              return new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
            },
            async writeValueWithResponse(bytes) { writes.push([id, [...bytes]]); },
          };
        } };
      } };
    },
    disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
  };
  let filters;
  const client = new BoardSession(new BleTransport({ requestDevice: async options => {
    requestedServices.push(...options.optionalServices);
    filters = options.filters;
    return ble;
  } }),
    { pendingStore: setup.pendingStore, wirelessPolling: false });
  try {
    await client.connect(new Uint8Array(32).fill(0xab));
    assert.equal(client.state.connected, true);
    assert.equal(BLE_SERVICE, "ef5c0000-7c91-4d70-8b32-6e856443f502");
    assert.deepEqual(filters, [{ services: [BLE_SERVICE] }, { namePrefix: "zf-" }]);
    assert.deepEqual(requestedServices, [BLE_SERVICE]);
    assert.deepEqual(discoveryOrder, ["zephyrforge_service_discovery"]);
    assert.deepEqual(requested, [1, 2, 3, 10, 12, 20, 256, 257, 13]);
    assert.equal(client.state.freshness[11], "unavailable");
    assert.equal(client.state.hardware.psram_total_bytes, 8 << 20);
    assert.equal(client.state.hardware.flash_total_bytes, 16 << 20);
    const sign = request => [...createHmac("sha256", Buffer.from("ab".repeat(32), "hex"))
      .update(Buffer.concat([nonce, Buffer.from("0102030405060708", "hex"), Buffer.from("PFBLECTL1"),
        Buffer.from(request)])).digest().subarray(0, 16)];
    assert.deepEqual(writes[0], [257, sign(Buffer.from("SESSION01"))]);
    writes.length = 0;
    await client.command(2, { flags: 1 });
    assert.deepEqual(writes[1], [20, [1, 1, 2, 1, 0, 0, 0, 0, 0]]);
    assert.deepEqual(writes[0], [257, sign(writes[1][1])]);
    patchState(client, { reboot_pending: false });
    writes.length = 0;
    await client.command(5, { args: [160, 0, 0, 3] });
    assert.deepEqual(writes[1], [20, [1, 2, 5, 0, 160, 0, 0, 3, 0]]);
    assert.deepEqual(writes[0], [257, sign(writes[1][1])]);
    patchState(client, { reboot_pending: false });
    await assert.rejects(client.command(5, { flags: 2, args: [160, 0, 0, 3] }), says(/requires USB/));
    await assert.rejects(client.command(1), says(/Unavailable capability/));
    for (const opcode of [3, 4, 6, 7, 8, 9, 10, 11, 12, 13]) {
      await assert.rejects(client.command(opcode), says(/requires USB/));
    }
    await client.readWireless();
    assert.equal(client.state.wireless.ssid_hex, "");
    await client.disconnect();
    values[1][17] |= CAP.SELF_TEST;
    requested.length = 0;
    await client.connect(new Uint8Array(32).fill(0xab));
    assert.equal(client.state.connected, true);
    assert.equal(client.state.error, null);
    assert.ok(requested.includes(11), "advertised benchmark status is discovered before polling");
    for (const id of [3, 10, 11]) assert.equal(client.state.freshness[id], "fresh");
    assert.equal(client.state.self_test.state, "idle");
    benchmark[1] = 7;
    await client.polling.pollReports();
    assert.equal(client.state.self_test.sequence, 7, "later polls keep reading live benchmark status");
  } finally {
    await client.disconnect();
    if (previous) Object.defineProperty(globalThis, "crypto", previous);
    else delete globalThis.crypto;
  }
});

test("BLE setup failures require an explicit new connection and retain the original failure", async () => {
  const ble = new EventTarget();
  const values = { 1: identity(), 2: config(), 3: telemetry(), 10: storage(), 12: status(),
    256: new Uint8Array(16) };
  let failures = 1, connects = 0, prompts = 0;
  ble.gatt = { connected: false,
    async connect() {
      connects++; this.connected = true;
      return { async getPrimaryService(uuid) {
        if (uuid === 0x1801) {
          return { async getCharacteristic() {
            return { async startNotifications() {} };
          } };
        }
        if (failures-- > 0) throw new Error("No matching service");
        return { async getCharacteristic(uuid) {
          const bytes = values[parseInt(uuid.slice(4, 8), 16)] ?? new Uint8Array(9);
          return { readValue: async () => new DataView(bytes.buffer), writeValueWithResponse: async () => {} };
        } };
      } };
    },
    disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
  };
  const client = new BoardSession(new BleTransport({ requestDevice: async () => { prompts++; return ble; } },
    { sleep: async () => {} }),
    { pendingStore: fakeConnection().pendingStore, sleep: async () => {}, wirelessPolling: false });
  const progress = [];
  const unsubscribe = client.store.subscribe(() => {
    if (client.state.connection_progress) progress.push(client.state.connection_progress.detail);
  });
  await client.connect(new Uint8Array(32).fill(0xab));
  assert.equal(client.state.connected, false);
  assert.deepEqual([prompts, connects], [1, 1]);
  assert.match(describe(client.state.error), /No matching service/);
  await client.connect(new Uint8Array(32).fill(0xab));
  assert.equal(client.state.connected, true);
  assert.deepEqual([prompts, connects], [2, 2]);
  assert.ok(progress.includes("gatt-connect") && progress.includes("encrypted-identity")
    && progress.includes("session-unlock"));
  assert.equal(client.state.connection_progress, null);
  await client.disconnect();
  failures = 3; connects = 0;
  await client.connect(new Uint8Array(32).fill(0xab));
  assert.equal(client.state.connected, false);
  assert.equal(connects, 1);
  assert.match(describe(client.state.error), /No matching service/);
  assert.equal(client.transport.bleKey, null);
  assert.equal(client.state.connection_progress, null);
  unsubscribe();
});

for (const stage of ["gatt-connect", "report-service", "session-unlock"]) {
  test(`BLE bounds stalled ${stage} and does not replay late setup`, async context => {
    context.mock.timers.enable({ apis: ["setTimeout"] });
    const ble = new EventTarget();
    let connects = 0, proofs = 0, release;
    let notify;
    const stalled = new Promise(resolve => { notify = resolve; });
    const hang = () => {
      notify();
      return new Promise(resolve => { release = resolve; });
    };
    ble.gatt = {
      connected: false,
      async connect() {
        connects++;
        if (stage === "gatt-connect") {
          await hang();
          this.connected = true;
          return {};
        }
        this.connected = true;
        return { async getPrimaryService(uuid) {
          if (uuid === 0x1801) {
            return { async getCharacteristic() { return { async startNotifications() {} }; } };
          }
          if (stage === "report-service") return hang();
          return { async getCharacteristic(uuid) {
            const id = parseInt(uuid.slice(4, 8), 16);
            return {
              async readValue() {
                if (id === 256) return hang();
                const value = identity();
                return new DataView(value.buffer);
              },
              async writeValueWithResponse() { proofs++; },
            };
          } };
        } };
      },
      disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
    };
    const previousWarn = console.warn;
    console.warn = () => {};
    const transport = new BleTransport({ requestDevice: async () => ble });
    try {
      const rejected = assert.rejects(
        transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal),
        error => error.code === REASON.BLE_SETUP_FAILED && error.detail.stage === stage);
      await stalled;
      context.mock.timers.tick(30_000);
      await rejected;
      assert.equal(connects, 1);
      assert.equal(transport.device, null);
      if (stage === "session-unlock") release(new DataView(new Uint8Array(16).buffer));
      else release({});
      await new Promise(resolve => setImmediate(resolve));
      assert.equal(proofs, 0, "late setup must not send a proof");
      assert.equal(ble.gatt.connected, false, "a late native connection must not remain open");
    } finally {
      console.warn = previousWarn;
      await transport.disconnect();
    }
  });
}

test("BLE serializes reads and proved writes, skips aborted queued I/O and continues after rejection", async () => {
  const transport = new BleTransport({});
  const calls = [];
  let release;
  transport.uid = "0102030405060708";
  transport.prove = async () => {
    calls.push("proof");
    await new Promise(resolve => setImmediate(resolve));
  };
  transport.characteristics.set(3, { async readValue() {
    calls.push(3);
    await new Promise(resolve => { release = resolve; });
    return telemetry();
  } });
  transport.characteristics.set(10, { async readValue() { calls.push(10); return storage(); } });
  transport.characteristics.set(12, { async readValue() { calls.push(12); return status(); } });
  transport.characteristics.set(20, { async writeValueWithResponse() { calls.push("write"); } });
  const signal = new AbortController().signal;
  const cancelled = new AbortController();
  const first = transport.readReport(3, signal);
  const second = transport.readReport(10, signal);
  const write = transport.writeReport(20, buildControlRequest(1, 2, { flags: 1 }), signal);
  const aborted = assert.rejects(transport.readReport(12, cancelled.signal), { name: "AbortError" });
  const last = transport.readReport(10, signal);
  cancelled.abort();
  const pending = [first, second, write, aborted, last];
  const settled = Promise.allSettled(pending);
  try {
    await new Promise(resolve => setImmediate(resolve));
    assert.deepEqual(calls, [3], "only one native GATT operation may be in flight");
    release();
    await Promise.all(pending);
    assert.deepEqual(calls, [3, 10, "proof", "write", 10]);
  } finally {
    release?.();
    await settled;
    await transport.disconnect();
  }
});

for (const [stage, failure, source] of [
  ["report-service", new DOMException("GATT operation not authorized.", "SecurityError")],
  ["encrypted-identity", new DOMException("GATT operation not authorized.", "SecurityError")],
  ["encrypted-identity", new DOMException("Connection already in progress.", "NetworkError")],
  ["encrypted-identity", new DOMException("GATT Server is disconnected.", "NetworkError")],
  ["session-unlock", new DOMException("Challenge read failed.", "NetworkError"), "challenge"],
  ["session-unlock", new DOMException("Proof write rejected.", "SecurityError"), "proof"],
]) {
  test(`BLE setup preserves ${failure.message} at ${stage}`, async () => {
    const ble = new EventTarget();
    let connects = 0, waits = 0, proofs = 0;
    const pairingWait = stage === "encrypted-identity" && failure.name === "SecurityError";
    ble.gatt = {
      connected: false,
      async connect() {
        connects++;
        this.connected = true;
        return { async getPrimaryService(uuid) {
          if (uuid === 0x1801) {
            return { async getCharacteristic() {
              return { async startNotifications() {} };
            } };
          }
          if (stage === "report-service") throw failure;
          return { async getCharacteristic(uuid) {
            const id = parseInt(uuid.slice(4, 8), 16);
            return {
              async readValue() {
                if (stage === "session-unlock" && id === 1) return new DataView(identity().buffer);
                if (source === "proof") return new DataView(new Uint8Array(16).buffer);
                throw failure;
              },
              async writeValueWithResponse() { throw failure; },
            };
          } };
        } };
      },
      disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
    };
    const warnings = [];
    const previousWarn = console.warn;
    console.warn = (...args) => warnings.push(args);
    const transport = new BleTransport({ requestDevice: async () => ble }, { sleep: async () => { waits++; } });
    if (stage !== "session-unlock") transport.prove = async () => { proofs++; };
    try {
      await assert.rejects(transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal),
        error => pairingWait ? error.code === REASON.BLE_PAIRING_TIMEOUT && describe(error).includes(failure.message)
          : error.code === REASON.BLE_SETUP_FAILED && error.detail.stage === stage
            && describe(error).includes(failure.message));
      assert.equal(connects, 1);
      assert.equal(waits, pairingWait ? 30 : 0);
      assert.equal(proofs, 0);
      assert.equal(warnings.length, connects);
      assert.ok(warnings.every(([, diagnostic]) => diagnostic.stage === stage));
      assert.equal(transport.bleKey, null);
      assert.equal(transport.device, null);
    } finally {
      console.warn = previousWarn;
      await transport.disconnect();
    }
  });
}

test("BLE keeps pairing consent alive on the same GATT link and honours cancellation", async () => {
  const ble = new EventTarget();
  let connects = 0, disconnects = 0, reads = 0, waits = 0, proofs = 0;
  ble.gatt = {
    connected: false,
    async connect() {
      connects++;
      this.connected = true;
      return { async getPrimaryService(uuid) {
        if (uuid === 0x1801) {
          return { async getCharacteristic() { return { async startNotifications() {} }; } };
        }
        return { async getCharacteristic() {
          return { async readValue() {
            reads++;
            if (reads < 3) throw new DOMException("GATT operation not authorized.", "SecurityError");
            const value = identity();
            return new DataView(value.buffer);
          } };
        } };
      } };
    },
    disconnect() { disconnects++; this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
  };
  const transport = new BleTransport({ requestDevice: async () => ble }, { sleep: async milliseconds => {
    assert.equal(milliseconds, 1000);
    assert.equal(ble.gatt.connected, true);
    assert.equal(disconnects, 0);
    assert.equal(proofs, 0);
    waits++;
  } });
  transport.prove = async () => { proofs++; };
  try {
    assert.equal(await transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal), true);
    assert.deepEqual([connects, disconnects, reads, waits, proofs], [1, 0, 3, 2, 1]);
    await transport.disconnect();
    reads = 0; proofs = 0;
    const cancelled = new AbortController();
    transport.sleep = async (_milliseconds, signal) => { cancelled.abort(); signal.throwIfAborted(); };
    await assert.rejects(transport.connect(new Uint8Array(32).fill(0xab), cancelled.signal), { name: "AbortError" });
    assert.equal(reads, 1);
    assert.equal(proofs, 0);
  } finally { await transport.disconnect(); }
});

for (const rejectedFirst of [false, true]) {
  test(`BLE bounds an unresolved encrypted read and retains a prior rejection (${rejectedFirst})`, async context => {
    context.mock.timers.enable({ apis: ["setTimeout"] });
    const ble = new EventTarget();
    let connects = 0, proofs = 0, reads = 0;
    let reading;
    const started = new Promise(resolve => { reading = resolve; });
    ble.gatt = {
      connected: false,
      async connect() {
        connects++;
        this.connected = true;
        return { async getPrimaryService(uuid) {
          if (uuid === 0x1801) {
            return { async getCharacteristic() { return { async startNotifications() {} }; } };
          }
          return { async getCharacteristic() {
            return { readValue() {
              if (rejectedFirst && reads++ === 0)
                throw new DOMException("GATT operation not authorized.", "SecurityError");
              reading();
              return new Promise(() => {});
            } };
          } };
        } };
      },
      disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
    };
    const transport = new BleTransport({ requestDevice: async () => ble }, { sleep: async () => {} });
    transport.prove = async () => { proofs++; };
    const previousWarn = console.warn;
    console.warn = () => {};
    try {
      const rejected = assert.rejects(
        transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal),
        error => error.code === REASON.BLE_PAIRING_TIMEOUT
          && (!rejectedFirst || describe(error).includes("GATT operation not authorized.")));
      await started;
      context.mock.timers.tick(30_000);
      await rejected;
      assert.equal(connects, 1);
      assert.equal(proofs, 0);
      assert.equal(ble.gatt.connected, false);
      assert.equal(transport.bleKey, null);
    } finally { console.warn = previousWarn; }
  });
}

test("BLE distinguishes proof rejection from ambiguous command-write failure", async () => {
  const transport = new BleTransport({});
  transport.uid = "0102030405060708";
  transport.device = { gatt: { connected: true } };
  let writes = 0;
  transport.characteristics.set(20, { async writeValueWithResponse() {
    writes++;
    throw new DOMException("Response was lost after dispatch", "NetworkError");
  } });
  const signal = new AbortController().signal;
  const report = buildControlRequest(1, OP.REBOOT, { flags: 1 });
  transport.prove = async () => { throw new DOMException("Proof rejected", "NetworkError"); };
  await assert.rejects(transport.writeReport(20, report, signal),
    error => error.code === REASON.BLE_PROOF_REJECTED && !error.uncertain
      && describe(error).includes("Proof rejected"));
  assert.equal(writes, 0, "a rejected proof prevents the command write");

  transport.prove = async () => {};
  await assert.rejects(transport.writeReport(20, report, signal),
    error => error.code === REASON.OUTCOME_UNCERTAIN && error.uncertain);
  assert.equal(writes, 1, "the ambiguous failure occurs after command dispatch");
});

test("BLE disconnect fences queued I/O when the same browser device object is reused", async () => {
  const transport = new BleTransport({});
  const device = Object.assign(new EventTarget(), { gatt: { disconnect() {} } });
  transport.device = device;
  let release, freshReads = 0, writes = 0;
  transport.characteristics.set(3, { async readValue() {
    await new Promise(resolve => { release = resolve; });
    return telemetry();
  } });
  transport.characteristics.set(20, { async writeValueWithResponse() { writes++; } });
  const signal = new AbortController().signal;
  const oldRead = assert.rejects(transport.readReport(3, signal), { code: REASON.CONNECTION_CHANGED });
  const oldWrite = assert.rejects(transport.writeReport(20, buildControlRequest(1, 1, { args: [0] }), signal),
    { code: REASON.CONNECTION_CHANGED });
  const pending = [oldRead, oldWrite];
  try {
    await new Promise(resolve => setImmediate(resolve));
    transport.onDisconnect();
    transport.device = device;
    transport.characteristics.set(3, { async readValue() { freshReads++; return telemetry(); } });
    pending.push(transport.readReport(3, signal));
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(freshReads, 1, "an old unresolved read must not hold up the new link");
    release();
    await Promise.all(pending);
    assert.equal(writes, 0, "queued writes from the old link must never reach the new device");
  } finally {
    release?.();
    await Promise.allSettled(pending);
    await transport.disconnect();
  }
});

test("BLE disconnect during a command proof cannot send its proof or command on the next link", async () => {
  const transport = new BleTransport({});
  const device = Object.assign(new EventTarget(), { gatt: { connected: true, disconnect() {} } });
  const signal = new AbortController().signal;
  let release, proofs = 0, writes = 0;
  transport.device = device;
  transport.uid = "0102030405060708";
  await transport.setControlKey(new Uint8Array(32).fill(0xab));
  transport.characteristics.set(256, { readValue: () => new Promise(resolve => { release = resolve; }) });
  const rejected = assert.rejects(
    transport.writeReport(20, buildControlRequest(1, OP.REBOOT, { flags: 1 }), signal),
    { code: REASON.CONNECTION_CHANGED });
  await new Promise(resolve => setImmediate(resolve));
  await transport.disconnect();
  transport.device = device;
  transport.uid = "0102030405060708";
  await transport.setControlKey(new Uint8Array(32).fill(0xab));
  transport.characteristics.set(256, { async readValue() { return new DataView(new Uint8Array(16).buffer); } });
  transport.characteristics.set(257, { async writeValueWithResponse() { proofs++; } });
  transport.characteristics.set(20, { async writeValueWithResponse() { writes++; } });
  release(new DataView(new Uint8Array(16).buffer));
  await rejected;
  assert.deepEqual([proofs, writes], [0, 0]);
  await transport.writeReport(20, buildControlRequest(2, OP.REBOOT, { flags: 1 }), signal);
  assert.deepEqual([proofs, writes], [1, 1]);
  await transport.disconnect();
});

test("BLE link loss rejects pending setup immediately instead of waiting for its deadline", async context => {
  context.mock.timers.enable({ apis: ["setTimeout"] });
  const ble = new EventTarget();
  let notify;
  const reading = new Promise(resolve => { notify = resolve; });
  ble.gatt = {
    connected: false,
    async connect() {
      this.connected = true;
      return { async getPrimaryService() {
        return { async getCharacteristic() {
          return { readValue() { notify(); return new Promise(() => {}); } };
        } };
      } };
    },
    disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
  };
  const transport = new BleTransport({ requestDevice: async () => ble });
  let settled = false;
  const rejected = assert.rejects(
    transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal),
    error => error.code === REASON.BLE_SETUP_FAILED && error.detail.stage === "encrypted-identity"
      && error.detail.error === REASON.CONNECTION_CHANGED).finally(() => { settled = true; });
  try {
    await reading;
    ble.gatt.disconnect();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(settled, true, "link loss must cancel the pending read without advancing the deadline");
    await rejected;
  } finally {
    context.mock.timers.tick(30_000);
    await rejected;
  }
});

test("BLE disposal fences a late chooser result without opening GATT or retaining its key", async () => {
  const ble = new EventTarget();
  let resolveChooser, notify, connects = 0;
  const choosing = new Promise(resolve => { notify = resolve; });
  ble.gatt = { connect() { connects++; }, disconnect() {} };
  const transport = new BleTransport({ requestDevice: () => {
    notify();
    return new Promise(resolve => { resolveChooser = resolve; });
  } });
  const rejected = assert.rejects(
    transport.connect(new Uint8Array(32).fill(0xab), new AbortController().signal),
    { code: REASON.CONNECTION_CHANGED });
  await choosing;
  await transport.dispose();
  resolveChooser(ble);
  await rejected;
  assert.equal(connects, 0);
  assert.equal(transport.device, null);
  assert.equal(transport.bleKey, null);
});

test("BLE rejects overlapping setup and a late old connect does not disconnect a replacement transport", async () => {
  const ble = new EventTarget();
  let release, notify, connects = 0;
  const connecting = new Promise(resolve => { notify = resolve; });
  ble.gatt = {
    connected: false,
    async connect() {
      if (++connects === 1) {
        notify();
        await new Promise(resolve => { release = resolve; });
      }
      this.connected = true;
      return { async getPrimaryService() {
        return { async getCharacteristic() {
          return { async readValue() { return new DataView(identity().buffer); } };
        } };
      } };
    },
    disconnect() { this.connected = false; ble.dispatchEvent(new Event("gattserverdisconnected")); },
  };
  const api = { requestDevice: async () => ble };
  const old = new BleTransport(api);
  const signal = new AbortController().signal;
  const rejected = assert.rejects(old.connect(new Uint8Array(32).fill(0xab), signal),
    error => error.code === REASON.BLE_SETUP_FAILED && error.detail.stage === "gatt-connect");
  await connecting;
  const importedKey = old.bleKey;
  const overlappingKey = new Uint8Array(32).fill(0xcd);
  await assert.rejects(old.connect(overlappingKey, signal), { code: REASON.CONNECTION_CHANGED });
  assert.equal(old.bleKey, importedKey);
  assert.ok(overlappingKey.every(byte => byte === 0));
  assert.equal(connects, 1);
  await old.dispose();
  await rejected;
  const fresh = new BleTransport(api);
  fresh.prove = async () => {};
  try {
    await fresh.connect(new Uint8Array(32).fill(0xab), signal);
    release();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(ble.gatt.connected, true);
    assert.equal(fresh.device, ble);
    assert.equal(connects, 2);
  } finally { await fresh.disconnect(); }
});

test("the bluetooth.md worked proof vector signs SESSION01 and a confirmed reboot", async () => {
  const previous = Object.getOwnPropertyDescriptor(globalThis, "crypto");
  Object.defineProperty(globalThis, "crypto", { configurable: true, value: webcrypto });
  try {
    const nonce = Uint8Array.from({ length: 16 }, (_, index) => index);
    const proofs = [];
    const transport = new BleTransport({});
    transport.characteristics.set(256, { readValue: async () => new DataView(nonce.slice().buffer) });
    transport.characteristics.set(257, { async writeValueWithResponse(bytes) { proofs.push(Buffer.from(bytes)); } });
    const key = Uint8Array.from({ length: 32 }, (_, index) => index);
    await transport.setControlKey(key);
    assert.ok(key.every(byte => byte === 0), "the caller's key bytes are wiped");
    const uid = Buffer.from("0001020304050607", "hex");
    const signal = new AbortController().signal;
    await transport.prove(uid, Buffer.from("SESSION01"), signal);
    await transport.prove(uid, Buffer.from("010702010000000000", "hex"), signal);
    assert.deepEqual(proofs.map(proof => proof.toString("hex")),
      ["7c583e03087e013dc444f219fa69cfe4", "c090cfe4b5d641b4dd4f8d710c7dad6d"]);
  } finally {
    if (previous) Object.defineProperty(globalThis, "crypto", previous);
    else delete globalThis.crypto;
  }
});
