// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

test("server dashboard keeps radio dialogs and confirmation controls without dropped features", () => {
  for (const path of ["../src/index.html"]) {
    const dashboard = readFileSync(new URL(path, import.meta.url), "utf8");
    const section = dashboard.split('aria-labelledby="settings-title"')[1].split("</section>")[0];
    const settings = dashboard.split('id="settings-dialog"')[1].split('id="configuration-dialog"')[0];
    assert.match(section, /id="settings-open"[^>]*>[\s\S]*?Boot configuration/);
    assert.doesNotMatch(section, /id="settings-save"|settings-controls/);
    assert.match(settings, /id="settings-save"/);
    assert.match(section, /class="pin-map-disclosure"/);
    assert.match(section, /id="board-uart"[\s\S]*id="board-storage-pins"/);
    assert.doesNotMatch(settings, /pin-map-disclosure/);
    const footer = dashboard.split('<footer class="status-line"')[1].split("</footer>")[0];
    assert.doesNotMatch(settings, /id="settings-note"/);
    assert.doesNotMatch(settings, /wireless-actions|wifi-open|ble-open/);
    for (const radio of ["wifi", "ble"]) {
      assert.match(settings, new RegExp(`id="settings-${radio}"[^>]*>[\\s\\S]*?value="0">Disabled`));
    }
    const board = settings.split('<div class="settings-controls">')[1]
      .split('<section class="wireless-panel"')[0];
    assert.deepEqual([...board.matchAll(/<label for="([^"]+)"/g)].map(match => match[1]), ["settings-clock"]);
    for (const radio of ["wifi", "ble"]) {
      assert.match(settings, new RegExp(`<header class="panel-head">[\\s\\S]*?id="${radio}-settings" hidden>`));
    }
    assert.doesNotMatch(board, /settings-storage|settings-tcp-cli|High-Speed/);
    assert.doesNotMatch(board, /type="checkbox"/);
    assert.doesNotMatch(board, /id="wifi-ssid"|id="wifi-password"|id="ble-secret"/);
    assert.match(settings, /id="ble-secret"[\s\S]*id="wifi-ssid"/);
    assert.match(settings, /id="wireless-discard"[^>]*hidden disabled/);
    assert.match(settings, /<section[^>]*id="wifi-panel"/);
    assert.match(dashboard, /id="wifi-resync"[^>]*hidden>Re-sync<\/button>/);
    assert.match(settings, /<section[^>]*id="ble-panel"/);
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
    assert.match(section, /id="settings-dirty-indicator" hidden>Unsaved changes/);
    assert.match(dashboard, /<dialog[^>]*id="board-switch-dialog"/);
    assert.match(dashboard, /id="reboot-board-target"/);
    assert.equal([...dashboard.matchAll(/id="settings-note"/g)].length, 1);
    assert.doesNotMatch(dashboard,
      /id="(self-test[^"]*|share-dialog|return-dialog|configuration-force-warning|cdc-state)"/);
    assert.doesNotMatch(dashboard, /\/console/);
    assert.match(dashboard, /id="led-colour"/);
    assert.match(dashboard, /id="benchmark-start"/);
    assert.match(dashboard, /id="benchmark-cancel"/);
    assert.match(dashboard, /id="benchmark-open"[^>]*aria-controls="benchmark-dialog"/);
    assert.match(dashboard, /id="benchmark-confirm-write"/);
    assert.doesNotMatch(dashboard, /benchmark-start-dialog|cancel-benchmark-start|confirm-benchmark-start/);
    const benchmark = dashboard.split('id="benchmark-dialog"')[1].split('id="msc-dialog"')[0];
    assert.match(benchmark, /id="benchmark-progress"/);
    assert.match(benchmark, /id="benchmark-result"/);
    assert.match(dashboard, /id="msc-toggle"/);
    assert.doesNotMatch(dashboard, /id="msc-enable"|id="msc-return"/);
  }
});
