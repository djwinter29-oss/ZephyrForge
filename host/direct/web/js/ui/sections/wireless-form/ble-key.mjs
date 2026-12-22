// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { describe } from "../../messages.mjs";
import { queryElement } from "../../dom.mjs";

/** @param {{generate: () => string, copy: (key: string) => Promise<void>, signal: () => AbortSignal,
 *   changed: () => void, setStatus: (id: string, message: string) => void}} options */
export function bindBleKey({ generate, copy, signal, changed, setStatus }) {
  /** @type {string | null} */
  let key = null;
  let revision = 0;
  const field = queryElement("input#direct-ble-secret");
  queryElement("button#direct-ble-generate").addEventListener("click", () => {
    if (queryElement("button#direct-ble-generate").disabled) return;
    try {
      key = generate();
      revision++;
      field.value = key;
      setStatus("direct-ble-key-status", "Copy this key before saving; the board cannot return it later.");
      changed();
    } catch (error) {
      setStatus("direct-ble-key-status", `Could not generate a secure key: ${describe(error)}`);
    }
  });
  queryElement("button#direct-ble-copy").addEventListener("click", async () => {
    if (!key) return;
    const activeSignal = signal(), current = revision;
    try {
      await copy(key);
      if (!activeSignal.aborted && current === revision) setStatus("direct-ble-key-status", "Key copied.");
    } catch {
      if (!activeSignal.aborted && current === revision)
        setStatus("direct-ble-key-status", "Could not copy the key. Select and copy it manually.");
    }
  });
  return {
    value: () => key,
    clear() {
      key = null;
      revision++;
      field.value = "";
      setStatus("direct-ble-key-status", "");
    },
  };
}
