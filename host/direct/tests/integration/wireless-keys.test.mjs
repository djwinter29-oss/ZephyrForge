// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { BOARD, connected, radio } from "../support/wireless.mjs";

test("all-zero32byte keys remain configured; only empty keys clear", async () => {
  for (const key of ["0".repeat(64), ""]) {
    const setup = await connected(); radio(setup);
    try {
      const saved = await setup.client.saveWireless({ ssid: "home", wifi_enabled: true, ble_enabled: key !== "",
        ble_key: key, board: { ...BOARD, radios: key === "" ? 1 : 3 } });
      assert.equal(saved.ble_key_configured, key !== "");
      assert.deepEqual(setup.sent.map(bytes => bytes[3]), [8, 5]);
      assert.equal(setup.sent[0][5], key === "" ? 0 : 32, "presence is determined by length, not byte values");
      assert.ok(setup.sent[0].slice(6).every(byte => byte === 0));
    } finally { await setup.client.disconnect(); }
  }
});
