// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

/** @file Wireless form presentation: apply a readiness/draft snapshot without performing device I/O. */
import { queryElement, setText } from "../../dom.mjs";

/**
 * @typedef {object} WirelessFormView
 * @property {boolean} available
 * @property {boolean} wirelessReady
 * @property {boolean} radioReady
 * @property {boolean} [persistent]
 * @property {import("./wireless-form.mjs").WirelessStatus | null} status
 * @property {import("./wireless-form-state.mjs").FormState} form
 * @property {import("./wireless-form.mjs").TestedPair | null} wifiStage
 * @property {number} remainingSeconds
 * @property {string | undefined} selectedSsidHex
 * @property {string | null} saveBlockReason
 * @property {string | null} bleKey
 */

/** @brief Render provisioning controls and the temporary-test summary from one snapshot.
 * @param {WirelessFormView} view */
export function renderWirelessForm({
  available, wirelessReady, radioReady, status, form, wifiStage, remainingSeconds, selectedSsidHex,
  saveBlockReason, bleKey, persistent = true,
}) {
  /** @param {string} id */
  const el = id => queryElement(`#${id}`);
  /** @param {string} id */
  const input = id => queryElement(`input#${id}`);
  const working = form.phase === "scanning" || form.phase === "testing";
  const blocked = form.phase !== "idle";
  const wifiVisible = available && (!persistent || input("direct-settings-wifi").checked);
  const bleVisible = available && persistent && input("direct-settings-ble").checked;
  el("direct-wifi-settings").hidden = !available;
  el("direct-ble-settings").hidden = !available || !persistent;
  el("direct-wifi-panel").hidden = !wifiVisible;
  el("direct-ble-key-panel").hidden = !bleVisible;
  for (const id of ["direct-settings-wifi", "direct-settings-ble"]) {
    input(id).disabled = !available || !persistent || !radioReady || !status || blocked;
  }
  for (const id of ["direct-wifi-scan", "direct-wifi-connect"]) {
    queryElement(`button#${id}`).hidden = !wifiVisible;
    queryElement(`button#${id}`).disabled = !wifiVisible || !wirelessReady || blocked;
  }
  queryElement("button#direct-wifi-connect").disabled ||= !input("direct-wifi-ssid").value;
  el("direct-wifi-connect").textContent = form.phase === "testing" ? "Testing…" : "Test connection";
  queryElement("button#direct-wifi-cancel").disabled = working || form.phase === "canceling"
    || form.cancelNeedsReconnect;
  queryElement("button#direct-wifi-cancel").hidden = !wifiVisible && !form.wifiTestAttempted && !blocked;
  el("direct-wifi-cancel").textContent = form.phase === "canceling" ? "Clearing…"
    : form.phase === "cancelFailed" ? "Retry clearing test" : "Clear Wi-Fi test";
  for (const id of ["direct-wifi-ssid", "direct-wifi-password"]) input(id).disabled = !wifiVisible || !wirelessReady || blocked;
  queryElement("button#direct-ble-generate").disabled = !bleVisible || !wirelessReady || !status || blocked;
  queryElement("button#direct-ble-generate").textContent = bleKey || status?.ble_key_configured
    ? "Regenerate key" : "Generate key";
  queryElement("button#direct-ble-copy").disabled = !bleKey;
  for (const button of Array.from(el("direct-wifi-networks").querySelectorAll("button"))) {
    button.disabled = blocked;
    button.setAttribute("aria-pressed", String(selectedSsidHex !== undefined
      && button.dataset.ssidHex === selectedSsidHex));
  }
  const summary = el("direct-wireless-summary");
  const summaryText = form.phase === "cancelFailed"
    ? `Could not clear the temporary Wi-Fi test: ${form.cancelError}. ${form.cancelNeedsReconnect
      ? "Reconnect the board before retrying." : "Use Retry clearing test before continuing."}`
    : available && !persistent ? "Wi-Fi scans and tests are temporary; settings saving and Bluetooth are unavailable."
    : available ? saveBlockReason ?? (input("direct-settings-wifi").checked && wifiStage?.use_tested_wifi
      ? wifiStage.remaining_seconds === null ? `Wi-Fi “${wifiStage.ssid}” tested and ready to save.`
        : `Wi-Fi “${wifiStage.ssid}” tested; expires in ${remainingSeconds}s.` : "") : "";
  setText({ "direct-wireless-summary": summaryText });
  summary.hidden = !summaryText;
}
