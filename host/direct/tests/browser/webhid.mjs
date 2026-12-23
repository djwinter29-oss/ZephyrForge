// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { identity, config, result, storage, telemetry, emit } from "../support/fixtures.mjs";

// A fake WebHID board installed before the production entry point reads navigator.hid.
const requests = [];
const sent = [];
let ssid = new TextEncoder().encode("browser-check");
let stagedMask = 0;
const feature = (id, report) => {
  const data = new Uint8Array(69);
  data[0] = id;
  data.set(report, 1);
  return new DataView(data.buffer);
};
const device = new EventTarget();
Object.assign(device, {
  vendorId: 0xcafe, productId: 0x4021, productName: "ZephyrForge",
  collections: [{ usagePage: 0xff00, usage: 1 }], opened: false,
  async open() { this.opened = true; },
  async close() { this.opened = false; },
  async sendFeatureReport(id, report) {
    sent.push([id, ...(ArrayBuffer.isView(report)
      ? new Uint8Array(report.buffer, report.byteOffset, report.byteLength) : new Uint8Array(report))]);
    const request = sent.at(-1);
    if (request[3] === 6) {
      ssid = Uint8Array.from(request.slice(6, 6 + request[5]));
      stagedMask = ssid.length ? 1 : 3;
    }
  },
  async receiveFeatureReport(id) {
    if (id === 1) return feature(id, identity());
    if (id === 2) return feature(id, config(ssid.length ? 1 : 0));
    if (id === 12) {
      const status = new Uint8Array(48);
      status[0] = 2;
      status[4] = (ssid.length ? 1 : 0) | stagedMask << 4;
      status[9] = ssid.length;
      status.set(ssid, 10);
      if (!ssid.length && stagedMask) status[47] = 3;
      return feature(id, status);
    }
    const request = sent.at(-1);
    const reply = result(request[2], request[3]);
    if (request[3] === 5) reply.set([0, 0, 0, ssid.length ? 1 : 0, stagedMask], 5);
    return feature(id, reply);
  },
});
const hid = new EventTarget();
hid.getDevices = async () => [device];
hid.requestDevice = async options => { requests.push(options); return [device]; };
Object.defineProperty(navigator, "hid", { configurable: true, value: hid });
Object.defineProperty(navigator, "bluetooth", { configurable: true, value: undefined });
window.directHid = {
  requests, sent,
  reports() { emit(device, 3, telemetry()); emit(device, 10, storage()); },
};
await import("../../web/js/app.mjs");
window.directHid.loaded = true;
