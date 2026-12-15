// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { createDocument } from "../../support/dom.mjs";
import { mountConnectionDialogs } from "../../../web/js/ui/dialogs/connection.mjs";

test("USB connection dialog stays open while busy and guards disconnects", async () => {
  const dom = createDocument();
  const previousDocument = globalThis.document;
  globalThis.document = dom.document;
  const calls = [];
  const errors = [];
  let hasUnsavedChanges = false;
  let session = {
    connectionGeneration: 0,
    state: { link: "usb", connected: false, reconnecting: false, busy: false },
    async connect(options) { calls.push(["connect", options]); this.state.connected = true; },
    async disconnect() { calls.push(["disconnect"]); this.state.connected = false; },
  };
  const dialogs = mountConnectionDialogs({
    getSession: () => session,
    hasUnsavedChanges: () => hasUnsavedChanges,
    reportError: message => errors.push(message),
    run: async operation => operation(),
  });
  try {
    await dom.fire("#usb-open", "click");
    assert.equal(session.state.link, "usb");
    assert.equal(dialogs[0].open, true);
    session.state.busy = true;
    const cancel = new Event("cancel", { cancelable: true });
    dialogs[0].dispatchEvent(cancel);
    assert.equal(cancel.defaultPrevented, true);
    await dom.fire("#usb-connection-close", "click");
    assert.equal(dialogs[0].open, true);
    session.state.busy = false;
    await dom.fire("#usb-connect", "click");
    assert.equal(session.state.connected, true);
    assert.equal(dialogs[0].open, false);

    session.state.hardware = { serial_number: "USB-1" };
    hasUnsavedChanges = true;
    await dom.fire("#usb-open", "click");
    await dom.fire("#usb-connect", "click");
    assert.equal(dialogs[1].open, true);
    assert.deepEqual(calls, [["connect", undefined]]);
    session.connectionGeneration += 1;
    await dom.fire("#confirm-disconnect", "click");
    assert.equal(session.state.connected, true);
    assert.match(errors[0], /Board changed/);

    await dom.fire("#usb-connect", "click");
    await dom.fire("#confirm-disconnect", "click");
    assert.equal(session.state.connected, false);
    assert.deepEqual(calls.at(-1), ["disconnect"]);
  } finally {
    dialogs.forEach(dialog => dialog.close());
    if (previousDocument === undefined) delete globalThis.document;
    else globalThis.document = previousDocument;
  }
});
