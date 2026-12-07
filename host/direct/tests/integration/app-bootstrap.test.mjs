// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { createDocument } from "../support/dom.mjs";

async function bootApp(t, { hostname = "localhost" } = {}) {
  const saved = {
    document: globalThis.document,
    window: globalThis.window,
    location: globalThis.location,
    navigator: Object.getOwnPropertyDescriptor(globalThis, "navigator"),
    secure: Object.getOwnPropertyDescriptor(globalThis, "isSecureContext"),
    sessionStorage: Object.getOwnPropertyDescriptor(globalThis, "sessionStorage"),
  };
  const { document } = createDocument();
  const handlers = new Map();
  const calls = [];
  const errors = [];
  let reloads = 0;
  let disposed = false;
  globalThis.document = document;
  globalThis.window = { addEventListener(type, handler) { handlers.set(type, handler); } };
  globalThis.location = { hostname, reload() { reloads++; } };
  Object.defineProperty(globalThis, "navigator", { configurable: true, value: { hid: new EventTarget() } });
  Object.defineProperty(globalThis, "isSecureContext", { configurable: true, value: true });
  Object.defineProperty(globalThis, "sessionStorage", { configurable: true, value: null });
  t.mock.method(globalThis, "fetch", async url => {
    calls.push(url);
    return { ok: false, status: 404 };
  });
  t.mock.method(console, "error", (...args) => errors.push(args));
  await import(`../../web/js/app.mjs?bootstrap=${Date.now()}-${Math.random()}`);
  await new Promise(resolve => setImmediate(resolve));
  const disposeApp = () => {
    if (disposed) return;
    handlers.get("pagehide")?.();
    disposed = true;
  };
  return {
    calls, errors, handlers, get reloads() { return reloads; }, pagehide: disposeApp,
    async dispose() {
      disposeApp();
      await new Promise(resolve => setImmediate(resolve));
      globalThis.document = saved.document;
      globalThis.window = saved.window;
      globalThis.location = saved.location;
      for (const [key, descriptor] of [["navigator", saved.navigator], ["isSecureContext", saved.secure],
        ["sessionStorage", saved.sessionStorage]]) {
        if (descriptor) Object.defineProperty(globalThis, key, descriptor);
        else delete globalThis[key];
      }
    },
  };
}

test("app boot makes no network request and restores cached pages by reloading", async t => {
  for (const hostname of ["localhost", "192.0.2.10"]) {
    const app = await bootApp(t, { hostname });
    assert.deepEqual(app.calls, [], "the page has no local relay to discover");
    assert.deepEqual(app.errors, []);
    app.pagehide();
    app.handlers.get("pageshow")?.({ persisted: true });
    assert.equal(app.reloads, 1, "a restored page reloads after pagehide disposed its session");
    await app.dispose();
  }
});
