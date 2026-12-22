// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { mountDashboard } from "../../web/js/ui/dashboard.mjs";
import { createTimerScope } from "../../web/js/timers.mjs";
import { fakeConnection, storage, telemetry, emit, patchState } from "../support/fixtures.mjs";

const radios = Number(new URLSearchParams(location.search).get("radios") ?? 0);
const { client, device } = fakeConnection({ radios });
const receiveFeatureReport = device.receiveFeatureReport.bind(device);
device.receiveFeatureReport = async id => {
  if (id !== 12 || !radios) return receiveFeatureReport(id);
  const status = new Uint8Array(48);
  status[0] = 2;
  status[4] = radios;
  if (radios & 1) {
    const ssid = new TextEncoder().encode("HomeDev");
    status[9] = ssid.length;
    status.set(ssid, 10);
  }
  return status;
};
const timers = createTimerScope();
const ready = async () => {
  await client.connect();
  emit(device, 10, storage());
  await client.readWireless();
  await Promise.resolve();
};
await ready();
const dashboard = mountDashboard({
  session: client, timers,
  environment: { secure: true, hid: true, now: Date.now, generateKey: () => "ab".repeat(32) },
});
window.directFixture = {
  client, ready, patch: changes => patchState(client, changes),
  telemetry: uptime => {
    const report = telemetry();
    new DataView(report.buffer).setBigUint64(4, BigInt(uptime), true);
    emit(device, 3, report);
  },
  dispose() { dashboard.dispose(); client.dispose(); timers.dispose(); },
};
