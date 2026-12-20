// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import assert from "node:assert/strict";
import test from "node:test";
import { renderWirelessStatus } from "../../../web/js/ui/sections/wireless.mjs";
import { withDocument, snapshot } from "../../support/view.mjs";
import { createDocument } from "../../support/dom.mjs";

test("Direct dashboard shows live Wi-Fi and Bluetooth state without treating unavailable reports as disabled", () =>
  withDocument((el, renderStatus) => {
  for (const render of [renderStatus]) {
    const state = { ...snapshot(), hardware: { ...snapshot().hardware, capabilities: 128,
      board_model: 1, serial_number: "50787D173E8C0000" } };
    for (const [wireless, expected] of [
      [{ wifi_enabled: false, ssid: "saved", wifi_state: "connected" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "", wifi_state: "failed" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connected", ipv4: "192.168.1.9" }, "HomeDev (192.168.1.9)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connecting" }, "HomeDev (connecting)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "failed" }, "HomeDev (disconnected)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "disabled" }, "HomeDev (disconnected)"],
      [{ wifi_enabled: true, ssid: "<script>", wifi_state: "connected", ipv4: "10.0.0.2" }, "<script> (10.0.0.2)"],
      [null, "--"],
    ]) {
      render({ ...state, wireless });
      assert.equal(el("#direct-wifi-state").textContent, expected);
      assert.equal(el("#direct-wifi-diagnostics").hidden, false);
    }
    for (const [wireless, expected] of [
      [{ wifi_enabled: true, ssid: "", wifi_state: "connected", ipv4: "0.0.0.0" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "", wifi_state: "connecting" }, "Disabled"],
      [{ wifi_enabled: false, ssid: "", wifi_state: "disabled" }, "Disabled"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connected", ipv4: "192.168.66.87" },
        "HomeDev (192.168.66.87)"],
      [{ wifi_enabled: true, ssid: "HomeDev", wifi_state: "connecting" }, "HomeDev (connecting)"],
    ]) {
      render({ ...state, link: "ble", wireless });
      assert.equal(el("#direct-wifi-state").textContent, expected);
    }
    for (const [wireless, expected] of [
      [{ ble_enabled: false, ble_key_configured: true, ble_state: "advertising" }, "Disabled"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "off" }, "Off"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "off" }, "Off"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "advertising" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: true, ble_state: "connected" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "connected" }, "ZF-73E8C"],
      [{ ble_enabled: true, ble_key_configured: false, ble_state: "advertising" }, "ZF-73E8C"],
      [null, "--"],
    ]) {
      render({ ...state, wireless });
      assert.equal(el("#direct-ble-state").textContent, expected);
      assert.equal(el("#direct-ble-diagnostics").hidden, false);
    }
    render({ ...state, hardware: { capabilities: 128 },
      wireless: { ble_enabled: true, ble_state: "connected" } });
    assert.equal(el("#direct-ble-state").textContent, "--");
    render({ ...state, wireless_error: "Wi-Fi status read failed: disconnected" });
    assert.equal(el("#direct-ble-state").textContent, "Unavailable");
    assert.equal(el("#direct-wifi-state").textContent, "Unavailable");
    assert.match(el("#direct-wifi-state").title, /read failed/);
    render({ ...state, connected: false });
    assert.equal(el("#direct-wifi-state").textContent, "--");
    render({ ...state, hardware: { capabilities: 16 } });
    assert.equal(el("#direct-wifi-diagnostics").hidden, true);
    assert.equal(el("#direct-ble-diagnostics").hidden, true);
  }
}));

test("Bluetooth name is an unverified default and clears on disabled, unavailable, or unsupported identity", () =>
  withDocument((el, render) => {
    const state = { ...snapshot(), hardware: { ...snapshot().hardware, capabilities: 128,
      board_model: 1, serial_number: "50787D173E8C0000" },
    wireless: { ble_enabled: true, ble_state: "advertising" } };
    render(state);
    assert.equal(el("#direct-ble-state").textContent, "ZF-73E8C");
    assert.match(el("#direct-ble-state").title, /actual name is not reported/);
    assert.match(el("#direct-ble-state").ariaLabel, /actual name is not reported/);
    for (const [change, expected] of [
      [{ connected: false }, "--"], [{ wireless_error: "Read failed" }, "Unavailable"],
      [{ wireless: { ble_enabled: false, ble_state: "advertising" } }, "Disabled"],
      [{ wireless: { ble_enabled: true, ble_state: "off" } }, "Off"],
      [{ hardware: { ...state.hardware, serial_number: "invalid" } }, "--"],
      [{ hardware: { ...state.hardware, board_model: 3 } }, "--"],
    ]) {
      render({ ...state, ...change });
      assert.equal(el("#direct-ble-state").textContent, expected);
      assert.equal(el("#direct-ble-state").ariaLabel, null);
    }
  }));

test("Bluetooth status is independent of legacy keys; unavailable reports stay distinct", () => {
  const previous = globalThis.document;
  const { document, element } = createDocument();
  globalThis.document = document;
  const snapshot = { connected: true, hardware: { capabilities: 128, serial_number: "AB" }, wireless: {
    wifi_enabled: true, ssid: "saved", wifi_state: "failed", ble_enabled: true, ble_state: "off",
    ble_key_configured: false,
  } };
  try {
    renderWirelessStatus(snapshot);
    assert.equal(element("#direct-ble-state").textContent, "Off");
    assert.doesNotMatch(element("#direct-wifi-state").textContent, /key/);
    renderWirelessStatus({ ...snapshot, wireless: { ...snapshot.wireless, ble_key_configured: true } });
    assert.equal(element("#direct-ble-state").textContent, "Off");
    renderWirelessStatus({ ...snapshot, connected: false });
    assert.equal(element("#direct-wifi-state").textContent, "--");
    renderWirelessStatus({ ...snapshot, wireless_error: "Read failed" });
    assert.equal(element("#direct-wifi-state").textContent, "Unavailable");
    assert.equal(element("#direct-wifi-state").title, "Read failed");
  } finally { globalThis.document = previous; }
});

test("fresh connected Wi-Fi renders plain text without a shell link", () => {
  const previous = globalThis.document;
  const { document, element } = createDocument();
  const wifi = element("#direct-wifi-state");
  globalThis.document = document;
  try {
    renderWirelessStatus({ connected: true, link: "usb", hardware: { capabilities: 128, serial_number: "board-a" },
      freshness: { 12: "fresh" },
      wireless: { wifi_enabled: true, wifi_state: "connected", ssid: "<script>", ipv4: "192.168.1.9",
        ble_enabled: false } });
    assert.equal(wifi.textContent, "<script> (192.168.1.9)");
    assert.equal(wifi.children.length, 0);
  } finally { globalThis.document = previous; }
});
