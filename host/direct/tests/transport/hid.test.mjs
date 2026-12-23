// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { matchesZephyrForge } from "../../web/js/protocol/codec.mjs";
import { describe } from "../../web/js/ui/messages.mjs";
import { CAPABILITIES, fakeConnection, emit, telemetry, memoryInventory } from "../support/fixtures.mjs";
import { OP } from "../../web/js/protocol/constants.mjs";

function padded(report, length) {
  const buffer = new Uint8Array(length + 2);
  buffer.set(report instanceof DataView
    ? new Uint8Array(report.buffer, report.byteOffset, report.byteLength) : report, 1);
  return new DataView(buffer.buffer, 1, length);
}

test("WebHID feature reports with report IDs work through connection and commands", async () => {
  for (const maximum of [false, true]) {
    const { client, device, sent } = fakeConnection({ moduleMemory: memoryInventory() });
    const receive = device.receiveFeatureReport;
    device.receiveFeatureReport = async id => {
      const report = await receive(id);
      const bytes = new Uint8Array(maximum ? 69 : report.byteLength + 1);
      bytes[0] = id;
      bytes.set(report, 1);
      return padded(bytes, bytes.length);
    };
    await client.connect();
    assert.equal(client.state.connected, true);
    assert.equal(client.state.hardware.flash_total_bytes, 16 << 20);
    await client.readWireless();
    await client.command(OP.SCAN);
    assert.equal(sent.length, 1);
    await client.disconnect();
  }
});

test("maximum-sized Windows feature and input buffers work through connection and commands", async () => {
  const { client, device, sent } = fakeConnection({ capabilities: CAPABILITIES | 32, moduleMemory: memoryInventory() });
  const receive = device.receiveFeatureReport;
  device.receiveFeatureReport = async id => padded(await receive(id), 68);
  await client.connect();
  assert.equal(client.state.connected, true);
  assert.equal(client.state.hardware.flash_total_bytes, 16 << 20);
  const input = new Uint8Array(34);
  input.set(telemetry());
  input[33] = 1;
  emit(device, 3, input);
  assert.equal(client.state.runtime, null);
  input[33] = 0;
  emit(device, 3, input);
  assert.equal(client.state.freshness[3], "fresh");
  const benchmark = new Uint8Array(34);
  benchmark[0] = 1;
  emit(device, 11, benchmark);
  assert.equal(client.state.freshness[11], "fresh");
  await client.readWireless();
  await client.command(OP.SCAN);
  assert.equal(sent.length, 1);
  await client.disconnect();
});

test("unexpected feature lengths and nonzero padding remain invalid", async () => {
  for (const [length, dirty] of [[25, false], [42, false], [69, false], [68, true]]) {
    const { client, device } = fakeConnection();
    const receive = device.receiveFeatureReport;
    device.receiveFeatureReport = async id => {
      const report = await receive(id);
      if (id !== 1) return report;
      const bytes = new Uint8Array(length);
      bytes.set(report.subarray(0, length));
      if (dirty) bytes[length - 1] = 1;
      return new DataView(bytes.buffer);
    };
    await client.connect();
    assert.equal(client.state.connected, false, `length ${length}, dirty ${dirty}`);
    assert.match(describe(client.state.error), /exactly 26|Unsupported HID layout version/);
    client.dispose();
  }
});

test("framed feature reports reject a wrong ID, nonzero padding and unexpected lengths", async () => {
  for (const [length, reportId, dirty] of [[27, 2, false], [69, 2, false], [69, 1, true], [28, 1, false]]) {
    const { client, device } = fakeConnection();
    const receive = device.receiveFeatureReport;
    device.receiveFeatureReport = async id => {
      const report = await receive(id);
      if (id !== 1) return report;
      const bytes = new Uint8Array(length);
      bytes[0] = reportId;
      bytes.set(report.subarray(0, length - 1), 1);
      if (dirty) bytes[length - 1] = 1;
      return padded(bytes, length);
    };
    await client.connect();
    assert.equal(client.state.connected, false, `length ${length}, ID ${reportId}, dirty ${dirty}`);
    assert.match(describe(client.state.error), new RegExp(`exactly 26 HID payload bytes; received ${dirty ? 68 : length}`));
    client.dispose();
  }
});

test("explicit connect always requests selection regardless of previously authorized devices", async () => {
  for (const count of [0, 1, 2]) {
    const { client, hid, device } = fakeConnection();
    const other = fakeConnection().device;
    let selections = 0;
    hid.getDevices = async () => [other, device].slice(0, count);
    hid.requestDevice = async options => {
      selections++;
      assert.deepEqual(options.filters, [{ vendorId: 0xcafe, usagePage: 0xff00, usage: 1, productId: 0x4021 }]);
      return [device];
    };
    await client.connect();
    assert.equal(selections, 1);
    assert.equal(client.state.connected, true);
    assert.equal(client.device, device);
    assert.equal(other.opened, false);
    await client.disconnect();
  }
});

test("cancelled or denied selection never opens a previously authorized device", async () => {
  for (const denied of [false, true]) {
    const { client, hid, device } = fakeConnection();
    hid.requestDevice = async () => {
      if (denied) throw new Error("Device permission denied");
      return [];
    };
    await client.connect();
    assert.equal(client.state.connected, false);
    assert.equal(client.state.busy, false);
    assert.equal(device.opened, false);
    assert.equal(describe(client.state.error), denied ? "Unexpected error: Device permission denied" : null);
  }
});

test("development HID filter uses the ZephyrForge VID:PID and the authorized vendor collection", () => {
  const { device } = fakeConnection();
  assert.equal(matchesZephyrForge(device), true);
  device.productId = 0x4011; assert.equal(matchesZephyrForge(device), false);
  device.productId = 0x4021; device.collections[0].usage = 2; assert.equal(matchesZephyrForge(device), false);
});
