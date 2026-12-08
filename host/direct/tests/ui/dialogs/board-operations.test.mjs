// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { createDocument } from "../../support/dom.mjs";
import { mountBoardOperationDialogs } from "../../../web/js/ui/dialogs/board-operations.mjs";

test("benchmark confirmation refuses a replacement board and MSC remains USB-only", async () => {
  const dom = createDocument();
  const previousDocument = globalThis.document;
  globalThis.document = dom.document;
  const calls = [];
  const errors = [];
  const session = {
    connectionGeneration: 1,
    state: { connected: true, link: "usb", hardware: { serial_number: "board-1" } },
    async benchmark(...args) { calls.push(["benchmark", ...args]); },
    async setMsc(...args) { calls.push(["msc", ...args]); },
  };
  const dialogs = mountBoardOperationDialogs({
    getSession: () => session,
    run: async operation => operation(),
    refresh() {},
    reportError: message => errors.push(message),
  });
  try {
    await dom.fire("#benchmark-open", "click");
    assert.equal(dom.element("dialog#benchmark-dialog").open, true);
    await dom.fire("#benchmark-start", "click");
    assert.deepEqual(calls, [], "the in-modal confirmation is enforced at the action boundary");
    assert.equal(dom.element("dialog#benchmark-dialog").open, true);
    dom.element("#benchmark-confirm-write").checked = true;
    dom.element("#benchmark-start").disabled = false;
    session.connectionGeneration++;
    session.state.hardware.serial_number = "board-2";
    await dom.fire("#benchmark-start", "click");
    assert.deepEqual(calls, []);
    assert.equal(errors.length, 1);
    assert.equal(dom.element("dialog#benchmark-dialog").open, true,
      "starting never opens another dialog or closes the benchmark view");
    await dom.fire("button#msc-toggle", "click");
    session.state.link = "ble";
    await dom.fire("#confirm-msc", "click");
    assert.deepEqual(calls, []);
    assert.equal(errors.length, 2);
    session.state.link = "usb";
    session.state.memory = { msc: { enabled: true } };
    await dom.fire("button#msc-toggle", "click");
    assert.match(dom.element("#msc-warning").textContent, /eject/i);
    assert.deepEqual(calls, [], "return still requires explicit eject confirmation");
    await dom.fire("#confirm-msc", "click");
    assert.deepEqual(calls, [["msc", false, true]]);
  } finally {
    dialogs.close();
    if (previousDocument === undefined) delete globalThis.document;
    else globalThis.document = previousDocument;
  }
});
