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
  const wifi = unavailable ?? (!wireless.wifi_enabled || !wireless.ssid ? "Disabled"
    : wireless.wifi_state === "connected" ? `${wireless.ssid} (${wireless.ipv4})`
      : `${wireless.ssid} (${wireless.wifi_state === "connecting" ? "connecting" : "disconnected"})`);
  const serial = state.hardware?.serial_number;
  const active = wireless?.ble_state === "connected" || wireless?.ble_state === "advertising";
  const expectedName = !unavailable && wireless?.ble_enabled && active && state.hardware?.board_model === 1
    && typeof serial === "string" && /^[0-9a-f]{12}0000$/i.test(serial)
    ? `ZF-${serial.slice(7, 12).toUpperCase()}` : null;
  const ble = unavailable ?? (!wireless.ble_enabled ? "Disabled" : !active ? "Off" : expectedName ?? "--");
  const nameDescription = "Expected default Bluetooth name; the actual name is not reported over USB.";
  const error = state.wireless_error ?? state.wireless_poll_error ?? "";
  return {
    hidden: !(state.hardware?.capabilities & CAP.WIRELESS),
    wifi, ble,
    wifiTitle: error,
    bleTitle: [error, expectedName ? nameDescription : ""].filter(Boolean).join(" "),
    bleLabel: expectedName ? `${expectedName}. ${nameDescription}` : null,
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
    if (name === "ble") status.ariaLabel = model.bleLabel;
  }
}
