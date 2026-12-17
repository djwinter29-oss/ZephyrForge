// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { OP } from "../../../protocol/constants.mjs";
import { createTimerScope } from "../../../timers.mjs";
import { queryElement, setText } from "../../dom.mjs";
import { renderWirelessForm } from "./wireless-form-view.mjs";
import { formTransition, IDLE_FORM } from "./wireless-form-state.mjs";
import { createWirelessFormTimers } from "./wireless-form-timers.mjs";
import { bindWifiOperations } from "./wifi-operations.mjs";

/**
 * @typedef {Partial<ReturnType<typeof import("../../../protocol/codec.mjs").decodeWireless>>} WirelessStatus
 * @typedef {ReturnType<typeof formTransition>} FormState
 * @typedef {import("./wireless-form-state.mjs").TestedPair} TestedPair
 * @typedef {{wireless: boolean, settings: boolean}} FormReadiness
 * @typedef {object} WirelessFormOptions
 * @property {(signal: AbortSignal)
 *   => Promise<ReturnType<typeof import("../../../protocol/codec.mjs").decodeScanEntry>[]>} scan
 * @property {(settings: import("../../../board/operations.mjs").WirelessPair,
 *   onProgress: (progress: import("../../../state/reducer.mjs").ReasonValue) => void,
 *   signal: AbortSignal) => Promise<{remaining_seconds: number | null, ipv4?: string}>} test
 * @property {(signal: AbortSignal) => Promise<void>} cancelTest
 * @property {() => boolean} ready
 * @property {() => boolean} [settingsReady]
 * @property {() => boolean} supported
 * @property {() => void} [changed]
 * @property {ReturnType<typeof createTimerScope>} [timerScope]
 * @property {() => number} [now]
 *
 * @typedef {object} WirelessForm
 * @property {AbortSignal} signal Draft lifecycle, aborted on reset.
 * @property {() => boolean} dirty
 * @property {() => boolean} operationBusy
 * @property {() => boolean} canSave
 * @property {() => string | null} saveBlockReason
 * @property {() => import("../../../board/operations.mjs").WirelessConfiguration | null} request
 * @property {(saved: WirelessStatus | null, error?: string) => void} finish
 * @property {() => void} reset
 * @property {() => void} dispose
 * @property {(state?: import("../../../state/reducer.mjs").DashboardState, readiness?: FormReadiness) => void} update
 */

/**
 * @brief Bind the Wi-Fi/Bluetooth provisioning dialogs. Status comes from the session-polled `state.wireless`
 * passed to `update`; this controller owns Wi-Fi operations, the shared lifecycle and configuration composition.
 * DOM availability and summary rendering are delegated to the view.
 * Device I/O runs only through the injected scan/test/cancelTest intents.
 * @param {WirelessFormOptions} options
 * @return {WirelessForm}
 */
export function bindWirelessForm({
  scan, test, cancelTest, ready, settingsReady = ready, supported, changed = () => {}, timerScope,
  now = () => Date.now(),
}) {
  const timers = timerScope?.createChild() ?? createTimerScope();
  /** @param {string} id */
  const el = id => queryElement(`#${id}`);
  /** @param {string} id */
  const input = id => queryElement(`input#${id}`);
  /** @param {string} id */
  const select = id => queryElement(`select#${id}`);
  let loaded = false;
  let persistent = true;
  let lifecycleController = new AbortController();
  /** @type {WirelessStatus | null} */
  let status = null;
  /** @type {ReturnType<typeof formTransition>} */
  let form = { ...IDLE_FORM };
  /** @param {Parameters<typeof formTransition>[1]} event */
  const dispatch = event => { form = formTransition(form, event); };

  /** @param {string} id @param {string | null | undefined} message */
  const setStatus = (id, message) => setText({ [id]: message });
  /** @param {string} id */
  const radioOn = id => select(id).value === "1";
  const remainingTestSeconds = () => form.wifiStage
    ? form.wifiStage.remaining_seconds === null ? 0
      : Math.max(0, form.wifiStage.remaining_seconds - Math.floor((now() - form.wifiStage.tested_at) / 1000)) : 0;
  const testExpired = () => Boolean(radioOn("direct-settings-wifi") && form.wifiStage?.use_tested_wifi
    && form.wifiStage.remaining_seconds !== null && remainingTestSeconds() === 0);
  const working = () => form.phase === "scanning" || form.phase === "testing";
  const clearing = () => form.phase === "canceling" || form.phase === "cancelFailed";
  const saveBlockReason = () => working() ? "Finish the wireless operation before saving."
    : clearing() ? "Clear the temporary Wi-Fi test before saving."
      : form.wifiTestAttempted && !form.wifiStage
        ? "Test the connection again or clear the temporary Wi-Fi test before saving."
        : testExpired() ? "Test credentials expired; test the connection again before saving."
          : null;
  /** @param {FormReadiness} [readiness] Same-snapshot gates during dashboard rendering only. */
  const refresh = readiness => {
    const available = supported();
    const wirelessReady = readiness?.wireless ?? ready();
    renderWirelessForm({ available, wirelessReady, radioReady: readiness?.settings ?? settingsReady(), persistent,
      status, form, wifiStage: form.wifiStage, remainingSeconds: remainingTestSeconds(),
      selectedSsidHex: form.selectedSsidHex,
      saveBlockReason: saveBlockReason() });
  };
  const notify = () => { refresh(); changed(); };
  const formTimers = createWirelessFormTimers({
    timers,
    onStageTick: () => refresh(),
    isExpired: () => testExpired(),
    onExpired: () => changed(),
  });
  const erasing = () => Boolean(supported() && status &&
    !radioOn("direct-settings-wifi") && status.wifi_enabled && status.ssid);
  const dirty = () => Boolean(form.wifiTestAttempted || erasing());
  /** @param {"direct-settings-wifi" | "direct-settings-ble"} id */
  const enableRadio = id => {
    if (!persistent) return;
    if (radioOn(id)) return;
    select(id).value = "1";
    select(id).dispatchEvent(new Event("change"));
  };
  const wifi = bindWifiOperations({
    form: () => form, dispatch, status: () => status, signal: () => lifecycleController.signal,
    scan, test, cancelTest, ready, now, timers: formTimers, setStatus, refresh, notify,
    enableWifi: () => enableRadio("direct-settings-wifi"),
  });
  // "input" fires before "change", so the dashboards' change handlers only ever see Enabled or Disabled.
  for (const [id, open] of /** @type {[string, () => void][]} */ ([["direct-settings-wifi", wifi.open]])) {
    let previous = select(id).value;
    select(id).addEventListener("focus", () => { previous = select(id).value; });
    el(id).addEventListener("input", () => {
      if (select(id).value === "configure") {
        select(id).value = previous;
        open();
      } else if (previous === "1" && select(id).value === "0" && id === "direct-settings-wifi"
          && form.wifiTestAttempted) {
        const signal = lifecycleController.signal;
        void wifi.discard().then(cleared => {
          if (signal.aborted) return;
          if (cleared) {
            previous = "0";
            changed();
          } else {
            select(id).value = "1";
            previous = "1";
            wifi.open();
            notify();
          }
        });
      } else {
        previous = select(id).value;
      }
      refresh();
    });
  }
  return {
    /** @brief Draft lifecycle; reset aborts it so old save completions cannot change a new draft. */
    get signal() { return lifecycleController.signal; },
    dirty,
    operationBusy: () => form.phase !== "idle",
    saveBlockReason,
    canSave: () => saveBlockReason() === null,
    /** @return {import("../../../board/operations.mjs").WirelessConfiguration | null} */
    request() {
      const blocked = saveBlockReason();
      if (blocked) throw new Error(blocked);
      if (!dirty()) return null;
      const wifi = radioOn("direct-settings-wifi");
      const ble = radioOn("direct-settings-ble");
      /** @type {import("../../../board/operations.mjs").WirelessConfiguration} */
      const config = { wifi_enabled: wifi, ble_enabled: ble,
        ssid: wifi ? form.wifiStage?.ssid ?? status?.ssid ?? "" : "" };
      const rawSsid = wifi ? form.wifiStage ? form.wifiStage.ssid_hex : status?.ssid_hex : undefined;
      if (rawSsid !== undefined) config.ssid_hex = rawSsid;
      if (wifi && form.wifiStage?.use_tested_wifi) config.use_tested_wifi = true;
      if (!wifi && status?.ssid) config.password = "";
      return config;
    },
    /** @param {WirelessStatus | null} saved @param {string} [error] */
    finish(saved, error) {
      wifi.clearInputs();
      if (saved) {
        status = { ...status, ...saved };
        wifi.clearStage();
        loaded = true;
        setStatus("direct-wifi-status", "Wireless settings saved.");
      } else {
        setStatus("direct-wifi-status", error);
      }
      notify();
    },
    reset() {
      lifecycleController.abort(new DOMException("Wireless form reset", "AbortError"));
      lifecycleController = new AbortController();
      formTimers.clear();
      dispatch({ type: "reset" });
      status = null;
      loaded = false;
      wifi.clearStage();
      el("direct-wifi-networks").replaceChildren();
      wifi.close();
    },
    dispose() {
      this.reset();
      timers.dispose();
    },
    /**
     * @brief Adopt the first polled wireless snapshot after (re)connect and apply recovery outcomes.
     * @param {import("../../../state/reducer.mjs").DashboardState} [state]
     * @param {FormReadiness} [readiness]
     */
    update(state, readiness) {
      persistent = state?.settings_supported !== false;
      let recoveredCancellation = false;
      if (form.phase === "cancelFailed" && state?.connected && !state.outcome_uncertain) {
        dispatch({ type: "recovered" });
        if (state.recovered_opcode === OP.CANCEL_TEST) {
          wifi.clearStage();
          dispatch({ type: "reset" });
          setStatus("direct-wifi-status", "Temporary Wi-Fi test cleared after reconnect.");
          recoveredCancellation = true;
        }
      }
      if (!loaded && state?.wireless && supported()) {
        status = state.wireless;
        loaded = true;
        if (!form.wifiStage && !form.wifiEdited) input("direct-wifi-ssid").value = status.ssid;
      }
      refresh(readiness);
      if (recoveredCancellation) changed();
    },
  };
}
