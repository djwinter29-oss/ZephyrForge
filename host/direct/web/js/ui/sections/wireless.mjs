// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

/** @file Device-information Wi-Fi and Bluetooth status rows */
import { CAP } from "../../protocol/constants.mjs";
import { queryElement } from "../dom.mjs";

/**
 * @brief Display text for the wireless status rows. Unavailable reports stay distinct from disabled radios.
 * @param {import("./status-model.mjs").DashboardPresentation} state Snapshot with display-text errors.
 */
export function deriveWirelessViewModel(state) {
  const wireless = state.wireless;
  const unavailable = !state.connected ? "--" : state.wireless_error ? "Unavailable" : !wireless ? "--" : null;
  const name = state.hardware?.serial_number ? `zf-${state.hardware.serial_number.slice(0, 5)}` : "ZephyrForge";
  const wifi = unavailable ?? (!wireless.wifi_enabled || !wireless.ssid ? "Disabled"
    : wireless.wifi_state === "connected" ? `${wireless.ssid} (${wireless.ipv4})`
      : `${wireless.ssid} (${wireless.wifi_state === "connecting" ? "connecting" : "disconnected"})`);
  const ble = unavailable ?? (!wireless.ble_enabled ? "Disabled"
    : !wireless.ble_key_configured && wireless.ble_state === "off" ? "Off (no control key)"
      : `${name} (${wireless.ble_state === "connected" ? "connected"
        : wireless.ble_state === "advertising" ? "advertising" : "starting"})`);
  return {
    hidden: !(state.hardware?.capabilities & CAP.WIRELESS),
    wifi, ble,
    wifiTitle: state.wireless_error ?? state.wireless_poll_error ?? "",
    bleTitle: state.wireless_error ?? state.wireless_poll_error ?? "",
  };
}

/**
 * @brief Render both wireless rows.
 * @param {import("./status-model.mjs").DashboardPresentation} state
 */
export function renderWirelessStatus(state) {
  const model = deriveWirelessViewModel(state);
  for (const name of ["wifi", "ble"]) {
    queryElement(`#direct-${name}-diagnostics`).hidden = model.hidden;
    const status = queryElement(`#direct-${name}-state`);
    status.title = model[`${name}Title`];
    status.textContent = model[name];
  }
}
