// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

// @ts-check

/** @param {string | null | undefined} serial */
export function defaultBoardName(serial) {
  return typeof serial === "string" && /^[0-9a-f]{12}0000$/i.test(serial)
    ? `ZF-${serial.slice(7, 12).toUpperCase()}` : null;
}
