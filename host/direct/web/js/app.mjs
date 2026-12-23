// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

// @ts-check

/** @file Dashboard page entry: composes the USB transport, board session and dashboard. */
import { BoardSession } from "./board/session.mjs";
import { HidTransport } from "./transport/hid.mjs";
import { createDashboardStore } from "./state/store.mjs";
import { createTimerScope } from "./timers.mjs";
import { mountDashboard } from "./ui/dashboard.mjs";

const timers = createTimerScope();
const store = createDashboardStore({});
/** @return {Navigator & {hid?: import("./transport/hid.mjs").HidApi}} */
const deviceNavigator = () => /** @type {Navigator & {hid?: import("./transport/hid.mjs").HidApi}} */ (navigator);

/** Browser facts injected into the UI; app.mjs is the only global reader. */
const environment = {
  get secure() { return Boolean(globalThis.isSecureContext); },
  get hid() { return Boolean(deviceNavigator().hid); },
  now: () => Date.now(),
  generateKey() {
    if (!globalThis.crypto?.getRandomValues) throw new Error("Secure random generation is unavailable.");
    const bytes = globalThis.crypto.getRandomValues(new Uint8Array(32));
    try { return Array.from(bytes, byte => byte.toString(16).padStart(2, "0")).join(""); }
    finally { bytes.fill(0); }
  },
  async copyKey(key) {
    if (!navigator.clipboard?.writeText) throw new Error("Clipboard unavailable.");
    await navigator.clipboard.writeText(key);
  },
};

const session = new BoardSession(new HidTransport(globalThis.isSecureContext ? deviceNavigator().hid : undefined),
  { timerScope: timers, store });
const dashboard = mountDashboard({ session, timers, environment });
window.addEventListener?.("pagehide", () => {
  dashboard.dispose();
  session.dispose();
  timers.dispose();
}, { once: true });
window.addEventListener?.("pageshow", event => {
  // Cached pages have disposed sessions; reload preserves the journal without resuming stale device state.
  if (event.persisted) location.reload();
});
