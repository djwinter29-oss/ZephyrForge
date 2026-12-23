// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { bindBleKey } from "../../../../web/js/ui/sections/wireless-form/ble-key.mjs";
import { createDocument } from "../../../support/dom.mjs";

test("key actions report failures and fence obsolete clipboard completions", async () => {
  const previous = globalThis.document;
  const { document, element, fire } = createDocument();
  globalThis.document = document;
  let generateFails = false, copyFails = false, completeCopy;
  let controller = new AbortController();
  const statuses = [];
  const key = bindBleKey({
    generate: () => { if (generateFails) throw new Error("unavailable"); return "ab".repeat(32); },
    copy: async () => {
      if (copyFails) throw new Error("clipboard");
      if (completeCopy === null) await new Promise(resolve => { completeCopy = resolve; });
    },
    signal: () => controller.signal,
    changed: () => {},
    setStatus: (_, message) => statuses.push(message),
  });
  try {
    await fire("#direct-ble-copy", "click");
    element("#direct-ble-generate").disabled = true;
    await fire("#direct-ble-generate", "click");
    assert.equal(key.value(), null);
    element("#direct-ble-generate").disabled = false;
    generateFails = true;
    await fire("#direct-ble-generate", "click");
    assert.match(statuses.at(-1), /unavailable/);
    generateFails = false;
    await fire("#direct-ble-generate", "click");
    assert.equal(key.value(), "ab".repeat(32));
    await fire("#direct-ble-copy", "click");
    assert.equal(statuses.at(-1), "Key copied.");
    copyFails = true;
    await fire("#direct-ble-copy", "click");
    assert.match(statuses.at(-1), /Select and copy/);
    copyFails = false;
    completeCopy = null;
    const pending = fire("#direct-ble-copy", "click");
    controller.abort();
    controller = new AbortController();
    key.clear();
    completeCopy();
    await pending;
    assert.equal(statuses.at(-1), "");
    assert.equal(key.value(), null);
    assert.equal(element("#direct-ble-secret").value, "");
  } finally { globalThis.document = previous; }
});
