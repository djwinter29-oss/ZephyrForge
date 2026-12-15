// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

// @ts-check

/**
 * @file USB connection dialog handlers.
 */
import { queryElement } from "../dom.mjs";
import { UI_TEXT } from "../messages.mjs";
import { boardTargetDescription, captureBoardTarget, runBoardConfirmation } from "./board-confirmation.mjs";

/**
 * @typedef {{getSession: () => import("../../board/session.mjs").BoardSession,
 *   hasUnsavedChanges?: () => boolean, reportError?: (message: string) => void,
 *   run: (operation: () => Promise<void>) => void}} ConnectionDialogOptions
 */

/**
 * @brief Bind USB connection and guarded dialog dismissal.
 * @param {ConnectionDialogOptions} options
 * @return {HTMLDialogElement[]}
 */
export function mountConnectionDialogs({ getSession, hasUnsavedChanges = () => false,
  reportError = () => {}, run }) {
  /** @param {string} id */
  const element = id => queryElement(`#${id}`);
  /** @param {string} id */
  const button = id => queryElement(`button#${id}`);
  const dialogs = /** @type {HTMLDialogElement[]} */ ([
    queryElement("dialog#usb-connection-dialog"), queryElement("dialog#disconnect-dialog"),
  ]);
  let disconnectTarget = null;
  const requestDisconnect = session => {
    disconnectTarget = captureBoardTarget(session);
    element("disconnect-target").textContent = boardTargetDescription(session);
    element("disconnect-warning").textContent = UI_TEXT.unsavedEditsWillBeLost;
    dialogs[1].showModal();
  };
  element("usb-open").addEventListener("click", () => {
    if (!button("usb-open").disabled) dialogs[0].showModal();
  });
  element("usb-connect").addEventListener("click", () => run(async () => {
    const session = getSession();
    if (button("usb-connect").disabled) return;
    if (session.state.connected || session.state.reconnecting) {
      if (session.state.connected && hasUnsavedChanges()) requestDisconnect(session);
      else await session.disconnect();
    } else {
      await session.connect();
      if (session.state.connected) dialogs[0].close();
    }
  }));
  element("cancel-disconnect").addEventListener("click", () => {
    disconnectTarget = null;
    dialogs[1].close();
  });
  element("confirm-disconnect").addEventListener("click", () => run(async () => {
    if (!dialogs[1].open) return;
    const target = disconnectTarget;
    disconnectTarget = null;
    dialogs[1].close();
    await runBoardConfirmation(target, getSession, reportError, UI_TEXT.disconnectBoardChanged,
      session => session.disconnect());
  }));
  dialogs[1].addEventListener("close", () => { disconnectTarget = null; });
  element("usb-connection-close").addEventListener("click", () => {
    if (!getSession().state.busy) dialogs[0].close();
  });
  dialogs[0].addEventListener("cancel", event => {
    if (getSession().state.busy) event.preventDefault();
  });
  return dialogs;
}
