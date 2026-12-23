// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { OP } from "../../../protocol/constants.mjs";
import { createTimerScope } from "../../../timers.mjs";
import { queryElement, setText } from "../../dom.mjs";
import { renderWirelessForm } from "./wireless-form-view.mjs";
import { formTransition, IDLE_FORM } from "./wireless-form-state.mjs";
import { createWirelessFormTimers } from "./wireless-form-timers.mjs";
import { bindWifiOperations } from "./wifi-operations.mjs";
import { bindBleKey } from "./ble-key.mjs";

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
 * @property {() => string} [generateKey]
 * @property {(key: string) => Promise<void>} [copyKey]
 *
 * @typedef {object} WirelessForm
 * @property {AbortSignal} signal Draft lifecycle, aborted on reset.
 * @property {() => boolean} dirty
 * @property {() => boolean} operationBusy
 * @property {() => boolean} canSave
 * @property {() => string | null} saveBlockReason
 * @property {() => string[]} saveWarnings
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
  now = () => Date.now(), generateKey = () => { throw new Error("Secure random generation is unavailable."); },
  copyKey = async () => { throw new Error("Clipboard unavailable."); },
}) {
  const timers = timerScope?.createChild() ?? createTimerScope();
  /** @param {string} id */
  const el = id => queryElement(`#${id}`);
  /** @param {string} id */
  const input = id => queryElement(`input#${id}`);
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
  const radioOn = id => input(id).checked;
  const remainingTestSeconds = () => form.wifiStage
    ? form.wifiStage.remaining_seconds === null ? 0
      : Math.max(0, form.wifiStage.remaining_seconds - Math.floor((now() - form.wifiStage.tested_at) / 1000)) : 0;
  const testExpired = () => Boolean(radioOn("direct-settings-wifi") && form.wifiStage?.use_tested_wifi
    && form.wifiStage.remaining_seconds !== null && remainingTestSeconds() === 0);
  const working = () => form.phase === "scanning" || form.phase === "testing";
  const clearing = () => form.phase === "canceling" || form.phase === "cancelFailed";
  const saveBlockReason = () => supported() && persistent && !status
    ? "Waiting for fresh wireless configuration before saving radio changes."
    : working() ? "Finish the wireless operation before saving."
    : clearing() ? "Clear the temporary Wi-Fi test before saving."
      : form.wifiTestAttempted && !form.wifiStage
        ? "Test the connection again or clear the temporary Wi-Fi test before saving."
        : radioOn("direct-settings-wifi") && form.wifiEdited
          ? "Network details changed; test the connection again before saving."
          : testExpired() ? "Test credentials expired; test the connection again before saving."
            : radioOn("direct-settings-wifi") && !status?.ssid && !form.wifiStage
              ? "Test a network before enabling Wi-Fi."
              : radioOn("direct-settings-ble") && !status?.ble_key_configured && !bleKey.value()
                ? "Generate a Bluetooth key before enabling Bluetooth."
                : null;
  /** @param {FormReadiness} [readiness] Same-snapshot gates during dashboard rendering only. */
  const refresh = readiness => {
    const available = supported();
    const wirelessReady = readiness?.wireless ?? ready();
    renderWirelessForm({ available, wirelessReady, radioReady: readiness?.settings ?? settingsReady(), persistent,
      status, form, wifiStage: form.wifiStage, remainingSeconds: remainingTestSeconds(),
      selectedSsidHex: form.selectedSsidHex,
      saveBlockReason: saveBlockReason(), bleKey: bleKey.value() });
  };
  const notify = () => { refresh(); changed(); };
  const bleKey = bindBleKey({ generate: generateKey, copy: copyKey, signal: () => lifecycleController.signal,
    changed: notify, setStatus });
  const formTimers = createWirelessFormTimers({
    timers,
    onStageTick: () => refresh(),
    isExpired: () => testExpired(),
    onExpired: () => changed(),
  });
  const erasing = () => Boolean(supported() && status &&
    !radioOn("direct-settings-wifi") && status.wifi_enabled && status.ssid);
  const dirty = () => Boolean(form.wifiTestAttempted || form.wifiEdited || erasing()
    || bleKey.value()
    || status && (typeof status.wifi_enabled === "boolean" && radioOn("direct-settings-wifi") !== status.wifi_enabled
      || typeof status.ble_enabled === "boolean" && radioOn("direct-settings-ble") !== status.ble_enabled));
  /** @param {"direct-settings-wifi" | "direct-settings-ble"} id */
  const enableRadio = id => {
    if (!persistent) return;
    if (radioOn(id)) return;
    input(id).checked = true;
    input(id).dispatchEvent(new Event("change"));
  };
  const wifi = bindWifiOperations({
    form: () => form, dispatch, status: () => status, signal: () => lifecycleController.signal,
    scan, test, cancelTest, ready, now, timers: formTimers, setStatus, refresh, notify,
    enableWifi: () => enableRadio("direct-settings-wifi"),
  });
  for (const id of ["direct-settings-wifi", "direct-settings-ble"]) {
    input(id).addEventListener("change", () => {
      if (id === "direct-settings-wifi" && !input(id).checked && form.wifiTestAttempted) {
        const signal = lifecycleController.signal;
        void wifi.discard().then(cleared => {
          if (signal.aborted) return;
          if (!cleared) {
            input(id).checked = true;
            input(id).dispatchEvent(new Event("change"));
          }
          notify();
        });
      }
      notify();
    });
  }
  return {
    /** @brief Draft lifecycle; reset aborts it so old save completions cannot change a new draft. */
    get signal() { return lifecycleController.signal; },
    dirty,
    operationBusy: () => form.phase !== "idle",
    saveBlockReason,
    saveWarnings() {
      const warnings = [];
      if (form.wifiStage?.use_tested_wifi) warnings.push("Wi-Fi credentials saved in flash are not encrypted.");
      if (erasing()) warnings.push("Disabling Wi-Fi permanently erases its saved credentials.");
      if (!radioOn("direct-settings-ble") && status?.ble_enabled && status.ble_key_configured)
        warnings.push("Disabling Bluetooth permanently erases its saved key.");
      if (bleKey.value() && !radioOn("direct-settings-ble"))
        warnings.push("The generated Bluetooth key is local only and will be lost on reboot.");
      return warnings;
    },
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
      const key = bleKey.value();
      if (ble && key) config.ble_key = key;
      else if (!ble && status?.ble_enabled && status.ble_key_configured) config.ble_key = "";
      return config;
    },
    /** @param {WirelessStatus | null} saved @param {string} [error] */
    finish(saved, error) {
      wifi.clearInputs();
      if (saved) {
        bleKey.clear();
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
      bleKey.clear();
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
      let loadedStatus = false;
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
        loadedStatus = true;
        if (!form.wifiStage && !form.wifiEdited) {
          input("direct-wifi-ssid").value = status.ssid;
          dispatch({ type: "loadSsid", ssidHex: status.ssid_hex });
        }
      }
      refresh(readiness);
      if (recoveredCancellation || loadedStatus) changed();
    },
  };
}
