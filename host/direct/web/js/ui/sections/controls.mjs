// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

/** @file Board-control view model and rendering: settings form gates and control buttons. */
import { CAP, REPORT } from "../../protocol/constants.mjs";
import { canRun } from "../../state/selectors.mjs";
import { queryElement, setText } from "../dom.mjs";
import { defaultBoardName } from "../identity.mjs";
import { describe } from "../messages.mjs";

const element = id => queryElement(`#${id}`);

/**
 * @typedef {{eligibility: ReturnType<typeof import("../../state/selectors.mjs").deriveOperationEligibility>,
 *   formBusy: boolean, settingsMessage: string | null, settingsDirty: boolean,
 *   wirelessDirty: boolean, wirelessSaveBlockReason: string | null}} ControlsUi
 */

/**
 * @brief Derive control labels, notes and gates. Operation gates come from `canRun`, so a disabled button and a
 * refused session call share one reason (shown as the button title).
 * @param {import("./status-model.mjs").DashboardPresentation} state Domain snapshot with display-text errors.
 * @param {ControlsUi} ui
 * @param {Pick<import("../dashboard.mjs").DashboardEnvironment, "secure" | "hid">} environment
 */
export function deriveControlsViewModel(state, ui, environment) {
  const { eligibility } = ui;
  const { storageReady } = eligibility;
  const reason = operation => ui.formBusy ? "Finish the wireless operation first."
    : describe(canRun(state, operation, eligibility).reason);
  const reasons = { "settings-reboot": reason("reboot"),
    "settings-save": ui.wirelessSaveBlockReason || reason("settings") };
  const usbUnsupported = !environment.secure || !environment.hid;
  const usbName = state.connected && state.hardware?.board_model === 1
    ? defaultBoardName(state.hardware.serial_number) : null;
  const mscEnabled = state.memory?.msc?.enabled;
  const settingsNote = ui.settingsMessage || (!state.connected ? "Connect to read the device settings."
    : !state.settings_supported ? "Persistent settings save is unavailable."
      : !storageReady ? "Waiting for fresh storage status." : "");
  return {
    settingsValues: !ui.settingsDirty ? state.settings : null,
    titles: Object.fromEntries(Object.entries(reasons).map(([id, text]) => [id, text ?? ""])),
    disabled: {
      "benchmark-start": ui.formBusy || !eligibility.benchmarkReady,
      "benchmark-cancel": ui.formBusy || !eligibility.benchmarkCancelReady,
      "benchmark-size": ui.formBusy || !eligibility.benchmarkReady,
      "msc-toggle": ui.formBusy || !eligibility.mscReady || typeof mscEnabled !== "boolean"
        || !mscEnabled && !state.memory?.initialized,
      "storage-open": !state.connected || !eligibility.benchmarkSupported,
      "usb-open": Boolean(state.busy),
      "usb-connect": Boolean(state.busy || usbUnsupported),
      "usb-connection-close": Boolean(state.busy),
      "settings-open": !state.connected,
      "settings-save": Boolean(reasons["settings-save"]) || !ui.settingsDirty && !ui.wirelessDirty,
      "settings-reboot": Boolean(reasons["settings-reboot"]),
    },
    text: {
      "usb-open": usbName ?? "USB",
      "usb-connect": state.connected || state.reconnecting ? "Disconnect" : "Select board",
      "usb-connection-status": usbUnsupported ? "USB HID requires a supported browser on HTTPS or localhost."
        : state.error || state.action_error ? state.error ?? state.action_error
          : state.busy ? "Connecting to the selected USB board…"
          : state.reconnecting ? "Reconnecting to the USB board…"
            : state.connected ? "Connected through USB." : "Select a ZephyrForge board to connect.",
      "settings-note": settingsNote,
      "msc-toggle": mscEnabled === true ? "Return to firmware" : "Enable USB drive",
    },
    hideStatus: !state.error && !state.action_error && Boolean(settingsNote),
  };
}

/**
 * @brief Apply the controls view model and the LED and USB storage visibility.
 * @type {(state: Parameters<typeof deriveControlsViewModel>[0], ui: ControlsUi,
 *   environment: Parameters<typeof deriveControlsViewModel>[2]) => void}
 */
export function renderControls(state, ui, environment) {
  const model = deriveControlsViewModel(state, ui, environment);
  const ledControl = /** @type {HTMLSelectElement} */ (queryElement("select#led-colour"));
  const ledRgb = state.settings?.led_rgb === true || state.hardware?.board_model === 1;
  const ledOptions = ledControl.options ? Array.from(ledControl.options) : [];
  for (const option of ledOptions) {
    const value = Number(option.value);
    option.hidden = Number.isInteger(value) && !ledRgb && value > 1;
  }
  const stateOption = ledOptions.find(option => option.value === "1");
  if (stateOption) stateOption.textContent = ledRgb ? "Red" : "On";
  element("led-control").hidden = !((state.hardware?.capabilities ?? 0) & CAP.LED);
  ledControl.value = state.freshness?.[REPORT.TELEMETRY] === "fresh"
    ? String(state.runtime?.led_colour ?? "") : "";
  ledControl.disabled = ui.formBusy || !ui.eligibility.ledReady;
  element("msc-controls").hidden = !((state.hardware?.capabilities ?? 0) & CAP.MSC);
  if (model.settingsValues) {
    ["direct-settings-wifi", "direct-settings-ble"].forEach((id, bit) => {
      queryElement(`input#${id}`).checked = Boolean(model.settingsValues.radios >> bit & 1);
    });
  }
  setText(model.text);
  element("usb-open").ariaLabel = model.text["usb-open"] === "USB" ? "USB connection"
    : `USB connection: ${model.text["usb-open"]}`;
  for (const [id, disabled] of Object.entries(model.disabled)) {
    if (id === "benchmark-size") queryElement(`input#${id}`).disabled = disabled;
    else queryElement(`button#${id}`).disabled = disabled;
  }
  for (const [id, title] of Object.entries(model.titles)) element(id).title = title;
  element("settings-note").hidden = !model.text["settings-note"];
  element("status-message").hidden = model.hideStatus;
}
