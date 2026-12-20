// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

// @ts-check
import { testedWireless } from "./api.mjs";
import {
  editWirelessRadio, wirelessCredentialActions, wirelessDirty, wirelessPairBytes, wirelessRadioEdited,
  wirelessRadioOn, wirelessSaveBlockReason, wirelessSaveIdentity, wirelessSaveRequest, wirelessSelectedRadios,
  wirelessTestExpired,
} from "./wireless-policy.mjs";

/**
 * @typedef {"wifi" | "ble"} Radio
 * @typedef {import("./wireless-policy.mjs").CredentialAction} CredentialAction
 * @typedef {import("./wireless-policy.mjs").WifiPair} WifiPair
 * @typedef {import("./wireless-policy.mjs").TestedPair} TestedPair
 * @typedef {import("./wireless-policy.mjs").WirelessConfiguration} WirelessConfiguration
 * @typedef {import("./wireless-policy.mjs").WirelessPolicyState} WirelessPolicyState
 * @typedef {WirelessConfiguration & {wifi_state?: string, ble_state?: string, ipv4?: string,
 * tcp_cli_started?: boolean}} WirelessStatus
 * @typedef {import("./wireless-policy.mjs").WirelessSave} WirelessSave
 */

/**
 * Show live radio state: Wi-Fi as "SSID (IP)" when connected or "SSID (state)" otherwise;
 * Bluetooth as its expected default name when active. Either shows Disabled when switched off or unconfigured.
 * @param {{wireless?: WirelessStatus | null, connected?: boolean, wireless_error?: string | null,
 * wireless_cleanup_required?: boolean, hardware?: {capabilities?: number,
 * serial_number?: string, board_model?: string | number} | null}} snapshot
 */
export function renderWirelessStatus(snapshot) {
  const wireless = snapshot.wireless;
  const unavailable = !snapshot.connected ? "--" : snapshot.wireless_error ? "Unavailable" : !wireless ? "--" : null;
  /** @param {string} name @param {() => string} text */
  const render = (name, text) => {
    const diagnostics = /** @type {HTMLElement} */ (document.querySelector(`#${name}-diagnostics`));
    diagnostics.hidden = !((snapshot.hardware?.capabilities ?? 0) & 128);
    const status = /** @type {HTMLElement} */ (document.querySelector(`#${name}-state`));
    const value = unavailable ?? text();
    if (status.childElementCount || status.textContent !== value) status.textContent = value;
    status.title = snapshot.wireless_error ?? "";
  };
  const wifiText = () => !wireless?.wifi_enabled || !wireless.ssid ? "Disabled"
    : `${wireless.ssid} (${wireless.wifi_state === "connected" ? wireless.ipv4
      : wireless.wifi_state === "connecting" ? "connecting" : "disconnected"})`;
  render("wifi", wifiText);
  const serial = snapshot.hardware?.serial_number;
  const model = snapshot.hardware?.board_model;
  const active = wireless?.ble_state === "advertising" || wireless?.ble_state === "connected";
  const showDefaultName = !unavailable && wireless?.ble_enabled && active
    && (model === 1 || model === "ESP32-S3-DevKitC-1")
    && typeof serial === "string" && /^[0-9a-f]{12}0000$/i.test(serial);
  const expectedName = showDefaultName ? `ZF-${serial.slice(7, 12).toUpperCase()}` : null;
  render("ble", () => !wireless?.ble_enabled ? "Disabled" : !active ? "Off" : expectedName ?? "--");
  const bleStatus = /** @type {HTMLElement} */ (document.querySelector("#ble-state"));
  const nameDescription = "Expected default Bluetooth name; the actual name is not reported over USB.";
  if (expectedName) bleStatus.title = nameDescription;
  bleStatus.ariaLabel = expectedName ? `${expectedName}. ${nameDescription}` : null;
}

/** Bind staged Wi-Fi/Bluetooth edits to one boot configuration save.
 * @param {{scan: () => Promise<import("./api.mjs").WirelessNetwork[]>,
 * test: (settings: WifiPair & {password: string}, progress: (phase: string) => void) =>
 * Promise<ReturnType<typeof testedWireless>>, cancelTest: () => Promise<unknown>,
 * ready: () => boolean, supported: () => boolean, settingsSupported?: () => boolean, cleanupRequired?: () => boolean,
 * readinessMessage?: () => string | null, changed?: () => void}} options
 */
export function bindWirelessForm({
  scan, test, cancelTest, ready, supported, settingsSupported = () => true, cleanupRequired = () => false,
  readinessMessage = () => null, changed = () => {},
}) {
  /** @param {string} id */
  const el = id => {
    const node = document.querySelector(`#${id}`);
    if (!node) throw new Error(`Missing wireless control: ${id}`);
    return /** @type {HTMLElement} */ (node);
  };
  /** @param {string} id */
  const input = id => {
    return /** @type {HTMLInputElement} */ (el(id));
  };
  /** @param {string} id */
  const button = id => /** @type {HTMLButtonElement} */ (el(id));
  const wifiPanel = el("wifi-panel");
  const scanDialog = /** @type {HTMLDialogElement} */ (el("wifi-scan-dialog"));
  // Reset advances the form lifetime; late test and cleanup continuations must not publish into it.
  let generation = 0;
  /** @type {WirelessConfiguration | null} */
  let status = null;
  /** @type {Partial<Record<Radio, boolean>>} */
  let draft = {};
  let ssid = "";
  let password = "";
  /** @type {string | null} */
  let bleKey = null;
  let keyRevision = 0;
  let configurationConflict = false;
  let foreignStage = false;
  let awaitingPair = false;
  /** @type {TestedPair | null} */
  let wifiStage = null;
  /** @type {WifiPair | null} */
  let wifiAttempt = null;
  /** @type {string | null} */
  let selectedSsidHex = null;
  let wifiEdited = false;
  let busy = false;
  let wifiCanceling = false;
  /** @type {string | null} */
  let wifiCancelError = null;
  let wifiCancelRequiresReconnect = false;
  /** @type {ReturnType<typeof setInterval> | null} */
  let testTimer = null;
  /** @type {ReturnType<typeof setInterval> | null} */
  let stagedTimer = null;

  /** @param {string} id @param {string | null | undefined} message */
  const setStatus = (id, message) => {
    const text = message ?? "";
    if (el(id).textContent !== text) el(id).textContent = text;
  };
  /** @param {"settings-wifi" | "settings-ble"} id */
  const radioOn = id => wirelessRadioOn(policyState(), id === "settings-wifi" ? "wifi" : "ble");
  /** @param {Radio} radio */
  const radioEdited = radio => wirelessRadioEdited(policyState(), radio);
  const radiosDirty = () => radioEdited("wifi") || radioEdited("ble");
  /** @param {Radio} radio @param {boolean} value */
  const editRadio = (radio, value) => {
    draft = editWirelessRadio(draft, status, radio, value);
    input(`settings-${radio}`).checked = value;
  };
  const synchronize = () => {
    for (const id of /** @type {const} */ (["settings-wifi", "settings-ble"]))
      input(id).checked = radioOn(id);
  };
  const remainingTestSeconds = () => wifiStage
    ? wifiStage.remaining_seconds === null ? 0
      : Math.max(0, wifiStage.remaining_seconds - Math.floor((performance.now() - wifiStage.tested_at) / 1000)) : 0;
  /** @returns {WirelessPolicyState} */
  const policyState = () => ({
    status, draft, ssid, password, bleKey, keyRevision, configurationConflict, foreignStage, awaitingPair,
    wifiStage, wifiAttempt, selectedSsidHex, wifiEdited,
    busy, wifiCanceling, wifiCancelError, cleanupRequired: cleanupRequired(),
    remainingTestSeconds: remainingTestSeconds(),
  });
  const saveBlockReason = () => wirelessSaveBlockReason(policyState());
  const credentialActions = () => wirelessCredentialActions(policyState());
  const dirty = () => wirelessDirty(policyState());
  const refresh = () => {
    const available = supported();
    const persistent = settingsSupported();
    const wifiVisible = available && (!persistent || radioOn("settings-wifi"));
    const wifiRecovery = Boolean(wifiAttempt || foreignStage || awaitingPair || wifiCanceling
      || wifiCancelError || cleanupRequired());
    const wifiBlocked = !available || !status || busy || wifiCanceling || wifiCancelError !== null || cleanupRequired();
    el("wifi-settings").hidden = !available;
    wifiPanel.hidden = !wifiVisible;
    el("ble-settings").hidden = !available || !persistent;
    el("ble-key-panel").hidden = !available || !persistent || !radioOn("settings-ble");
    button("ble-generate").disabled = !available || !persistent || !status || !ready() || busy
      || wifiCanceling || wifiCancelError !== null || cleanupRequired() || !radioOn("settings-ble");
    button("ble-generate").textContent = bleKey || status?.ble_key_configured ? "Regenerate key" : "Generate key";
    button("ble-copy").disabled = !bleKey;
    for (const id of ["wifi-scan", "wifi-connect"]) {
      button(id).hidden = !wifiVisible;
      button(id).disabled = !wifiVisible || !ready() || busy || wifiCanceling || wifiCancelError !== null;
    }
    for (const id of ["wifi-scan", "wifi-connect"]) button(id).disabled ||= wifiBlocked;
    button("wifi-connect").disabled ||= !ssid;
    button("wifi-connect").textContent = testTimer !== null ? "Testing…" : "Test connection";
    button("wifi-cancel").disabled = busy || wifiCanceling || wifiCancelRequiresReconnect;
    button("wifi-cancel").hidden = !wifiVisible && !wifiRecovery;
    button("wifi-cancel").textContent = wifiCanceling ? "Clearing…"
      : wifiCancelError || cleanupRequired() ? "Retry clearing test" : "Clear Wi-Fi test";
    for (const id of ["wifi-ssid", "wifi-password"]) input(id).disabled = !wifiVisible || wifiBlocked;
    for (const network of Array.from(
      /** @type {HTMLCollectionOf<HTMLButtonElement>} */ (el("wifi-networks").children))) {
      network.disabled = wifiBlocked;
      network.setAttribute("aria-pressed", String(selectedSsidHex !== null
        && network.dataset.ssidHex === selectedSsidHex));
    }
    const stagedWifi = available && radioOn("settings-wifi") && wifiStage?.use_tested_wifi;
    const expiredTest = stagedWifi && wirelessTestExpired(policyState());
    const stagedSsid = wifiStage?.ssid ?? "";
    const seconds = remainingTestSeconds();
    const summaryMessage = wifiCancelError
      ? `Could not clear temporary Wi-Fi credentials: ${wifiCancelError}. ${wifiCancelRequiresReconnect
        ? "Use Re-sync before retrying; if unavailable, reconnect the board and reload the dashboard."
        : "Use Retry clearing test."}`
      : available && !persistent ? "Wi-Fi scans and tests are temporary; settings saving and Bluetooth are unavailable."
      : available ? saveBlockReason() ?? (stagedWifi
        ? expiredTest ? `Wi-Fi test for “${stagedSsid}” expired; test the network again before saving.`
          : wifiStage?.remaining_seconds !== null && seconds <= 60
            ? `Wi-Fi test for “${stagedSsid}” expires in less than one minute. `
            + "Save now or test the network again."
            : `Wi-Fi “${stagedSsid}” tested and ready to save.`
        : !ready() ? readinessMessage() ?? "" : "") : "";
    setStatus("wireless-summary", summaryMessage);
    el("wireless-summary").hidden = !el("wireless-summary").textContent;
    const readiness = available && !ready()
      ? readinessMessage() ?? "" : "";
    setStatus("wifi-readiness", readiness);
    el("wifi-readiness").hidden = !readiness;
    const countdown = stagedWifi && wifiStage?.remaining_seconds !== null
      ? expiredTest ? "Test expired; test the network again."
        : `Test expires in ${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}.`
      : "";
    setStatus("wireless-countdown", countdown);
    el("wireless-countdown").hidden = !countdown;
  };
  const ssidBytes = wirelessPairBytes;
  /** @param {WirelessConfiguration} wireless @param {string} [ssid] */
  const configuration = (wireless, ssid = ssidBytes(wireless)) => JSON.stringify([
    ssid, wireless.wifi_enabled, wireless.ble_enabled,
    wireless.ble_key_configured,
  ]);
  /** @param {"settings-wifi" | "settings-ble"} id */
  const enableRadio = id => {
    if (radioOn(id)) return;
    editRadio(id === "settings-wifi" ? "wifi" : "ble", true);
  };
  const clearWifiInputs = () => {
    password = "";
    input("wifi-password").value = "";
  };
  /** @param {import("./api.mjs").WirelessNetwork[]} networks */
  const renderNetworks = networks => {
    const list = el("wifi-networks");
    list.replaceChildren();
    networks.forEach(network => {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "wifi-network";
      button.setAttribute("aria-pressed", "false");
      button.dataset.ssidHex = network.ssid_hex ?? "";
      const name = document.createElement("span");
      name.textContent = network.ssid;
      const details = document.createElement("small");
      details.textContent = `${network.security ?? (network.secured ? "Secured" : "Open")} · ${network.rssi} dBm`;
      button.append(name, details);
      button.addEventListener("click", () => {
        if (wifiCancelError) return;
        input("wifi-ssid").value = ssid = network.ssid;
        selectedSsidHex = network.ssid_hex ?? null;
        wifiEdited = true;
        el("wifi-manual-label").hidden = false;
        el("wifi-password-label").hidden = !network.secured;
        clearWifiInputs();
        setStatus("wifi-status", "Network details changed. Test the connection before saving.");
        scanDialog.close();
        input(network.secured ? "wifi-password" : "wifi-ssid").focus();
        refresh();
        changed();
      });
      list.append(button);
    });
  };
  const testCleared = () => {
    clearInterval(stagedTimer ?? undefined);
    stagedTimer = null;
    wifiStage = null;
    wifiAttempt = null;
    foreignStage = false;
    awaitingPair = false;
    wifiEdited = false;
    wifiCancelError = null;
    wifiCancelRequiresReconnect = false;
    if (draft.wifi === true && !status?.ssid) editRadio("wifi", false);
    input("wifi-ssid").value = ssid = status?.ssid ?? "";
    selectedSsidHex = status?.ssid_hex ?? null;
    el("wifi-manual-label").hidden = false;
    el("wifi-password-label").hidden = false;
    clearWifiInputs();
    refresh();
    changed();
  };
  const discardWifi = async () => {
    if (wifiCanceling || wifiCancelRequiresReconnect) return false;
    const current = generation;
    if (wifiAttempt || foreignStage || awaitingPair || cleanupRequired()) {
      wifiCanceling = true;
      refresh();
      changed();
      try {
        await cancelTest();
        if (current !== generation) return false;
      } catch (error) {
        if (!(error instanceof Error)) throw error;
        if (current !== generation) return false;
        wifiCancelError = error.message;
        wifiCancelRequiresReconnect = error.name === "UnknownOutcomeError"
          || ["AbortError", "TimeoutError"].includes(error.name) || error instanceof TypeError;
        setStatus("wifi-status", `Could not clear the temporary Wi-Fi test: ${error.message}`);
        return false;
      } finally {
        if (current === generation) {
          wifiCanceling = false;
          refresh();
          changed();
        }
      }
    }
    testCleared();
    return true;
  };

  for (const id of /** @type {const} */ (["settings-wifi", "settings-ble"])) {
    const radio = id === "settings-wifi" ? "wifi" : "ble";
    const changeRadio = () => {
      const value = input(id).checked;
      editRadio(radio, value);
      if (!value) {
        if (id === "settings-wifi" && wifiAttempt) {
          const current = generation;
          void discardWifi().then(cleared => {
            if (current !== generation) return;
            if (!cleared) editRadio(radio, true);
            refresh();
            changed();
          });
        }
      }
      refresh();
      changed();
    };
    el(id).addEventListener("change", changeRadio);
  }
  el("wifi-scan").addEventListener("click", async () => {
    if ((settingsSupported() && !radioOn("settings-wifi")) || !ready() || busy || wifiCanceling || wifiCancelError)
      return;
    const current = generation;
    el("wifi-networks").replaceChildren();
    if (!scanDialog.open) scanDialog.showModal();
    busy = true;
    setStatus("wifi-scan-status", "Scanning for nearby networks…");
    refresh();
    changed();
    try {
      const networks = await scan();
      if (current !== generation) return;
      renderNetworks(networks);
      setStatus("wifi-scan-status", networks.length ? `Found ${networks.length} networks.` : "No networks found.");
    } catch (error) {
      if (!(error instanceof Error)) throw error;
      if (current === generation)
        setStatus("wifi-scan-status", `${error.message} Close this dialog to return to configuration and recovery.`);
    }
    finally { if (current === generation) { busy = false; refresh(); changed(); } }
  });
  el("wifi-other").addEventListener("click", () => {
    scanDialog.close();
    el("wifi-password-label").hidden = false;
    input("wifi-ssid").focus();
  });
  el("wifi-scan-close").addEventListener("click", () => scanDialog.close());
  button("ble-generate").addEventListener("click", () => {
    if (button("ble-generate").disabled) return;
    if (!globalThis.crypto?.getRandomValues) {
      setStatus("ble-key-status", "Secure key generation is unavailable in this browser.");
      return;
    }
    try {
      const bytes = globalThis.crypto.getRandomValues(new Uint8Array(32));
      bleKey = Array.from(bytes, byte => byte.toString(16).padStart(2, "0")).join("");
      keyRevision++;
      input("ble-key").value = bleKey;
      setStatus("ble-key-status", "Copy this key before saving; the board cannot return it later.");
      refresh();
      changed();
    } catch (error) {
      if (!(error instanceof Error)) throw error;
      setStatus("ble-key-status", `Could not generate a secure key: ${error.message}`);
    }
  });
  button("ble-copy").addEventListener("click", async () => {
    if (!bleKey) return;
    if (!globalThis.navigator?.clipboard?.writeText) {
      setStatus("ble-key-status", "Clipboard unavailable. Select and copy the key manually.");
      return;
    }
    const current = generation;
    const revision = keyRevision;
    try {
      await globalThis.navigator.clipboard.writeText(bleKey);
      if (current === generation && revision === keyRevision && bleKey) setStatus("ble-key-status", "Key copied.");
    } catch {
      if (current === generation && revision === keyRevision && bleKey)
        setStatus("ble-key-status", "Could not copy the key. Select and copy it manually.");
    }
  });
  input("wifi-ssid").addEventListener("input", () => {
    ssid = input("wifi-ssid").value;
    selectedSsidHex = null;
    el("wifi-password-label").hidden = false;
    wifiEdited = true;
    setStatus("wifi-status", "Network details changed. Test the connection before saving.");
    refresh();
    changed();
  });
  input("wifi-password").addEventListener("input", () => {
    password = input("wifi-password").value;
    wifiEdited = true;
    setStatus("wifi-status", "Network details changed. Test the connection before saving.");
    refresh();
    changed();
  });
  button("wifi-connect").addEventListener("click", async () => {
    if ((settingsSupported() && !radioOn("settings-wifi")) || !ready() || busy || wifiCanceling || wifiCancelError)
      return;
    if (!ssid) return;
    const current = generation;
    const started = performance.now();
    busy = true;
    clearInterval(stagedTimer ?? undefined);
    stagedTimer = null;
    wifiStage = null;
    awaitingPair = false;
    let phase = "Starting";
    let announcedPhase = "";
    let announcedLongWait = false;
    const progress = () => {
      const elapsed = Math.floor((performance.now() - started) / 1000);
      setStatus("wifi-progress", elapsed < 30
        ? `Testing “${ssid}”: ${phase}… ${elapsed}s (up to 30s).`
        : `Testing “${ssid}”: ${phase}… ${elapsed}s; waiting for the final result.`);
      el("wifi-progress").hidden = false;
      if (phase !== announcedPhase) {
        announcedPhase = phase;
        setStatus("wifi-status", `Testing “${ssid}”: ${phase}…`);
      } else if (elapsed >= 30 && !announcedLongWait) {
        announcedLongWait = true;
        setStatus("wifi-status", `Testing “${ssid}”: still waiting for the final result.`);
      }
    };
    progress();
    testTimer = setInterval(progress, 1000);
    refresh();
    changed();
    try {
      const ssidHex = selectedSsidHex;
      wifiAttempt = { ssid, ...(ssidHex !== null ? { ssid_hex: ssidHex } : {}) };
      const result = testedWireless(await test({ ...wifiAttempt, password }, next => {
        if (current !== generation || !next || next === phase) return;
        phase = next;
        progress();
      }));
      if (current !== generation) return;
      wifiStage = { ...wifiAttempt,
        use_tested_wifi: true, tested_at: performance.now(),
        remaining_seconds: result.remaining_seconds, test_generation: result.test_generation, test_id: result.test_id };
      foreignStage = false;
      clearInterval(stagedTimer ?? undefined);
      if (result.remaining_seconds !== null) {
        stagedTimer = setInterval(() => {
          refresh();
          if (!wirelessTestExpired(policyState())) return;
          clearInterval(stagedTimer ?? undefined);
          stagedTimer = null;
          changed();
        }, 1000);
      }
      wifiEdited = false;
      enableRadio("settings-wifi");
      clearWifiInputs();
      setStatus("wifi-status", `Connected to “${ssid}” (${result.ipv4 || "IP assigned"}). Click Save&Reboot.`);
    } catch (error) {
      if (!(error instanceof Error)) throw error;
      if (current === generation) setStatus("wifi-status", error.message);
    } finally {
      if (current === generation) {
        clearInterval(testTimer ?? undefined);
        testTimer = null;
        setStatus("wifi-progress", "");
        el("wifi-progress").hidden = true;
        busy = false;
        refresh();
        changed();
      }
    }
  });
  button("wifi-cancel").addEventListener("click", async () => {
    if (busy || wifiCanceling) return;
    const current = generation;
    if (await discardWifi() && current === generation) setStatus("wifi-status", "Wi-Fi test cleared.");
  });
  const reset = () => {
    generation++;
    clearInterval(testTimer ?? undefined);
    clearInterval(stagedTimer ?? undefined);
    testTimer = null;
    stagedTimer = null;
    busy = false;
    wifiCanceling = false;
    wifiCancelError = null;
    wifiCancelRequiresReconnect = false;
    status = null;
    draft = {};
    bleKey = null;
    keyRevision++;
    input("ble-key").value = "";
    setStatus("ble-key-status", "");
    if (scanDialog.open) scanDialog.close();
    configurationConflict = false;
    foreignStage = false;
    awaitingPair = false;
    synchronize();
    wifiStage = null;
    wifiAttempt = null;
    selectedSsidHex = null;
    wifiEdited = false;
    clearWifiInputs();
    input("wifi-ssid").value = ssid = "";
    el("wifi-manual-label").hidden = false;
    el("wifi-password-label").hidden = false;
    setStatus("wifi-status", "");
    setStatus("wifi-scan-status", "");
    setStatus("wifi-progress", "");
    el("wifi-progress").hidden = true;
    wifiPanel.hidden = true;
    el("wifi-networks").replaceChildren();
  };

  return {
    clearTest: discardWifi,
    conflicted: () => configurationConflict,
    async discardEdits() {
      if (!configurationConflict || !ready() || busy || wifiCanceling) return false;
      const current = generation;
      if (!await discardWifi()) {
        return false;
      }
      if (current !== generation) return false;
      reset();
      refresh();
      changed();
      return true;
    },
    /** @param {boolean} completed @param {string} [message] */
    cancelResolved(completed, message) {
      wifiCancelRequiresReconnect = false;
      if (completed) testCleared();
      else { refresh(); changed(); }
      if (message) setStatus("wifi-status", message);
    },
    dirty,
    radioEdited,
    /** @param {number} saved */
    selectedRadios: saved => wirelessSelectedRadios(policyState(), saved),
    credentialActions,
    testedNetworkName: () => wifiStage?.ssid ?? null,
    operationBusy: () => busy || wifiCanceling || wifiCancelError !== null,
    inFlight: () => busy || wifiCanceling,
    hasDraftEdits: () => dirty() || wifiEdited || bleKey !== null,
    hasUnappliedDraft: () => (wifiEdited && !radioOn("settings-wifi")) || (bleKey !== null && !radioOn("settings-ble")),
    saveBlockReason,
    saveIdentity: () => wirelessSaveIdentity(policyState()),
    /** @returns {WirelessSave} */
    request() {
      const blocked = saveBlockReason();
      if (blocked) throw new Error(blocked);
      return wirelessSaveRequest(policyState());
    },
    /** @param {WirelessConfiguration | null} saved @param {string} [error] */
    finish(saved, error) {
      clearWifiInputs();
      if (saved) {
        status = saved;
        draft = {};
        bleKey = null;
        input("ble-key").value = "";
        setStatus("ble-key-status", "");
        synchronize();
        clearInterval(stagedTimer ?? undefined);
        stagedTimer = null;
        configurationConflict = false;
        foreignStage = false;
        awaitingPair = false;
        wifiStage = null;
        wifiAttempt = null;
        selectedSsidHex = null;
        wifiEdited = false;
        wifiCancelError = null;
        wifiCancelRequiresReconnect = false;
        wifiCanceling = false;
        setStatus("wifi-status", "Wireless settings saved.");
      } else {
        setStatus("wifi-status", error);
      }
      refresh();
      changed();
    },
    reset,
    update: refresh,
    /** @param {WirelessConfiguration} fresh */
    initialize(fresh) {
      if (!supported() || !ready() || fresh.stale || busy || wifiCanceling || configurationConflict) return;
      const stagedPair = fresh.ssid_staged === true || fresh.password_staged === true || fresh.pair_tested === true;
      foreignStage = fresh.key_staged === true || stagedPair && !wifiAttempt;
      if (foreignStage) { refresh(); return; }
      if (status && (dirty() || radiosDirty() || wifiEdited || bleKey !== null || wifiCancelError)) {
        // Feature 12 reports the temporary candidate SSID while testing, not the saved network.
        const ownCandidate = wifiStage && fresh.test_generation === wifiStage.test_generation
          && fresh.pair_tested === true && fresh.ssid_staged === true && fresh.password_staged === true
          && ssidBytes(fresh) === ssidBytes(wifiStage);
        awaitingPair = Boolean(wifiStage && !ownCandidate);
        const expectedSsid = stagedPair ? ssidBytes(status) : ssidBytes(fresh);
        if (configuration(status) !== configuration(fresh, expectedSsid)) configurationConflict = true;
      } else {
        status = fresh;
        input("wifi-ssid").value = ssid = status.ssid;
        selectedSsidHex = status.ssid_hex ?? null;
      }
      synchronize();
      refresh();
    },
  };
}
