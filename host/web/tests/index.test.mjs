// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

test("server dashboard keeps radio dialogs and confirmation controls without dropped features", () => {
  for (const path of ["../src/index.html"]) {
    const dashboard = readFileSync(new URL(path, import.meta.url), "utf8");
    const section = dashboard.split('aria-labelledby="identity-title"')[1].split("</section>")[0];
    const settings = dashboard.split('id="settings-dialog"')[1].split("</dialog>")[0];
    assert.match(section, /<h2 id="identity-title">\s*<button[^>]*id="settings-open"[^>]*>Device information/);
    assert.match(section, /id="settings-open"[^>]*aria-controls="settings-dialog"/);
    assert.match(section, /aria-label="Hardware identity"[\s\S]*class="pin-map-disclosure"/);
    assert.doesNotMatch(section, /class="button"[^>]*id="settings-open"/);
    assert.doesNotMatch(section, /id="settings-save"|settings-controls/);
    assert.match(settings, /id="settings-save"/);
    const footer = dashboard.split('<footer class="status-line"')[1].split("</footer>")[0];
    assert.doesNotMatch(settings, /id="settings-note"/);
    assert.doesNotMatch(settings, /wireless-actions|wifi-open|ble-open/);
    for (const radio of ["wifi", "ble"]) {
      assert.match(settings, new RegExp(`id="settings-${radio}" type="checkbox"`));
    }
    assert.match(settings, /id="wifi-panel-title">Wi-Fi network<\/h3>[\s\S]*id="settings-wifi"/);
    assert.match(settings, /id="ble-panel-title">Bluetooth<\/h3>[\s\S]*id="settings-ble"/);
    assert.match(settings, /id="settings-dialog-title">Boot configuration/);
    assert.doesNotMatch(settings, /id="wifi-configure"/);
    assert.doesNotMatch(settings, /id="ble-configure"/);
    const board = settings.split('<div class="settings-controls">')[1].split('<p id="wireless-summary"')[0];
    assert.match(board, /id="wifi-settings" hidden>[\s\S]*id="ble-settings" hidden>/);
    assert.doesNotMatch(board, /settings-storage|settings-tcp-cli|High-Speed/);
    assert.match(settings, /id="wifi-panel"[^>]*hidden[\s\S]*id="wifi-ssid"[\s\S]*id="wifi-password"/);
    assert.doesNotMatch(settings, /id="ble-secret"/);
    assert.match(settings, /id="wireless-discard"[^>]*hidden disabled/);
    assert.match(dashboard, /id="wifi-panel"[^>]*hidden/);
    assert.doesNotMatch(dashboard, /<dialog[^>]*id="wifi-(dialog|panel)"/);
    assert.match(dashboard, /<dialog[^>]*id="wifi-scan-dialog"/);
    assert.match(settings, /id="ble-generate"[\s\S]*id="ble-copy"/);
    assert.match(dashboard, /id="wifi-resync"[^>]*hidden>Re-sync<\/button>/);
    assert.doesNotMatch(dashboard, /<dialog[^>]*id="ble-dialog"/);
    assert.match(dashboard, /id="wifi-networks"[^>]*role="group"/);
    assert.doesNotMatch(dashboard, /role="listbox"|role="option"/);
    assert.doesNotMatch(dashboard, /id="wireless-save"/);
    assert.match(dashboard, /id="configuration-wireless-warning" hidden/);
    assert.match(dashboard,
      /id="configuration-dialog"[^>]*aria-describedby="configuration-dialog-summary configuration-warning"/);
    assert.match(footer, /role="status" aria-live="polite"/);
    assert.doesNotMatch(footer, /<footer[^>]*role="status"/);
    assert.match(footer, /id="status-message" role="status" aria-live="polite"/);
    assert.match(footer, /id="settings-note" role="status" aria-live="polite"/);
    assert.doesNotMatch(section, /id="settings-dirty-indicator"/);
    assert.match(dashboard, /<dialog[^>]*id="board-switch-dialog"/);
    assert.match(dashboard, /id="reboot-board-target"/);
    assert.equal([...dashboard.matchAll(/id="settings-note"/g)].length, 1);
    assert.doesNotMatch(dashboard,
      /id="(self-test[^"]*|share-dialog|return-dialog|configuration-force-warning|cdc-state)"/);
    assert.doesNotMatch(dashboard, /\/console/);
    assert.match(dashboard, /id="led-colour"/);
    assert.match(dashboard, /id="benchmark-start"/);
    assert.match(dashboard, /id="benchmark-cancel"/);
    assert.match(dashboard, /id="msc-toggle"/);
    assert.doesNotMatch(dashboard, /id="msc-(enable|return)"/);
  }
});
