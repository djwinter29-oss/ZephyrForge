// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

// @ts-check

/**
 * @file Storage benchmark and USB ownership confirmation handlers.
 */
import { queryElement } from "../dom.mjs";
import { UI_TEXT } from "../messages.mjs";
import { captureBoardTarget, runBoardConfirmation } from "./board-confirmation.mjs";

/**
 * @typedef {{getSession: () => import("../../board/session.mjs").BoardSession,
 *   run: (operation: () => Promise<void>) => void,
 *   refresh: () => void,
 *   reportError: (message: string) => void}} BoardOperationDialogOptions
 */

/**
 * @brief Bind guarded benchmark and USB storage ownership dialogs.
 * @param {BoardOperationDialogOptions} options
 */
export function mountBoardOperationDialogs({ getSession, run, refresh, reportError }) {
  /** @param {string} id */
  const element = id => queryElement(`#${id}`);
  /** @param {string} id */
  const button = id => queryElement(`button#${id}`);
  const benchmarkDetailsDialog = queryElement("dialog#benchmark-dialog");
  const mscDialog = queryElement("dialog#msc-dialog");
  /** @type {ReturnType<typeof captureBoardTarget> | null} */
  let benchmarkDialogTarget = null;
  /** @type {ReturnType<typeof captureBoardTarget> | null} */
  let storageTarget = null;
  let storageEnabled = false;

  element("benchmark-open").addEventListener("click", () => {
    if (button("benchmark-open").disabled || button("benchmark-open").hidden) return;
    benchmarkDialogTarget = captureBoardTarget(getSession());
    benchmarkDetailsDialog.showModal();
  });
  benchmarkDetailsDialog.addEventListener("close", () => {
    benchmarkDialogTarget = null;
    /** @type {HTMLInputElement} */ (element("benchmark-confirm-write")).checked = false;
    refresh();
  });
  element("benchmark-close").addEventListener("click", () => benchmarkDetailsDialog.close());
  element("benchmark-confirm-write").addEventListener("change", refresh);
  element("benchmark-start").addEventListener("click", () => run(async () => {
    const confirmation = /** @type {HTMLInputElement} */ (element("benchmark-confirm-write"));
    if (button("benchmark-start").disabled || !confirmation.checked) return;
    const size = Number(/** @type {HTMLInputElement} */ (element("benchmark-size")).value);
    confirmation.checked = false;
    refresh();
    const target = benchmarkDialogTarget;
    await runBoardConfirmation(target, getSession, reportError, UI_TEXT.benchmarkBoardChanged,
      session => session.benchmark(true, size, true));
  }));
  element("benchmark-cancel").addEventListener("click", () => run(async () => {
    const session = getSession();
    if (!button("benchmark-cancel").disabled) await session.benchmark(false, 0, false);
  }));

  button("msc-toggle").addEventListener("click", () => {
    if (button("msc-toggle").disabled) return;
    const session = getSession();
    storageEnabled = session.state.memory?.msc?.enabled !== true;
    storageTarget = captureBoardTarget(session);
    element("msc-dialog-title").textContent = UI_TEXT.storageTitle(storageEnabled);
    element("msc-warning").textContent = UI_TEXT.storageWarning(storageEnabled);
    element("confirm-msc").textContent = UI_TEXT.storageConfirm(storageEnabled);
    mscDialog.showModal();
  });
  element("cancel-msc").addEventListener("click", () => {
    storageTarget = null;
    mscDialog.close();
  });
  element("confirm-msc").addEventListener("click", () => run(async () => {
    if (!mscDialog.open) return;
    const target = storageTarget;
    const enabled = storageEnabled;
    storageTarget = null;
    mscDialog.close();
    if (target?.link === "ble") {
      reportError(UI_TEXT.storageBoardChanged);
      return;
    }
    await runBoardConfirmation(target, getSession, reportError, UI_TEXT.storageBoardChanged,
      session => session.setMsc(enabled, !enabled));
  }));

  return {
    /** @brief Close operation dialogs after the board disconnects and discard their confirmations. */
    close() {
      benchmarkDialogTarget = null;
      storageTarget = null;
      benchmarkDetailsDialog.close();
      mscDialog.close();
    },
    /** @brief Register keyboard dismissal for both operation dialogs. */
    dialogs: [benchmarkDetailsDialog, mscDialog],
  };
}
