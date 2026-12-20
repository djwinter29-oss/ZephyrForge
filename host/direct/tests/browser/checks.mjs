// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { bindWirelessForm } from "../../web/js/ui/sections/wireless-form/wireless-form.mjs";

const results = document.querySelector("#results");
const report = (name, error) => {
  const item = document.createElement("li");
  item.textContent = `${error ? "FAIL" : "PASS"} ${name}${error ? `: ${error.message}` : ""}`;
  item.dataset.result = error ? "fail" : "pass";
  results.append(item);
};
const check = (condition, message) => {
  if (!condition) throw new Error(message);
};
const waitFor = async (condition, message) => {
  const deadline = Date.now() + 2000;
  while (!condition() && Date.now() < deadline) await new Promise(resolve => setTimeout(resolve, 10));
  check(condition(), message);
};
const run = async (name, action) => {
  try {
    await action();
    report(name);
  } catch (error) {
    report(name, error);
  }
};

const dashboard = document.querySelector("#dashboard");
dashboard.style.width = "1000px";
dashboard.style.height = "800px";
dashboard.src = "../../web/index.html";
await new Promise((resolve, reject) => {
  dashboard.addEventListener("load", resolve, { once: true });
  dashboard.addEventListener("error", reject, { once: true });
});
const page = dashboard.contentDocument;

await run("connection dialog opens with focus and Escape closes it", async () => {
  const opener = page.querySelector("#usb-open");
  const dialog = page.querySelector("#usb-connection-dialog");
  opener.focus();
  opener.click();
  check(dialog.open, "USB dialog did not open");
  check(dialog.contains(page.activeElement), "focus did not move into the dialog");
  const escape = new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true });
  page.activeElement.dispatchEvent(escape);
  check(escape.defaultPrevented && !dialog.open, "Escape did not close the dialog");
  check(page.activeElement === opener, "focus was not restored to the opener");
});

await run("dashboard fits a narrow viewport without horizontal overflow", async () => {
  dashboard.style.width = "360px";
  dashboard.style.height = "800px";
  await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
  check(page.documentElement.scrollWidth <= page.documentElement.clientWidth, "page overflows horizontally");
});

await run("dashboard exposes only USB connection controls", async () => {
  check(page.querySelector("#usb-open"), "USB connection control is missing");
  check(!page.querySelector("#bluetooth-open"), "Bluetooth connection control must not be present");
  check(!page.querySelector("#bluetooth-connection-dialog"), "Bluetooth connection dialog must not be present");
});

await run("Wi-Fi selection and cancellation failure/retry keep accurate state", async () => {
  let cancelAttempts = 0;
  let completeCancel;
  let notifications = 0;
  let testFails = false;
  const form = bindWirelessForm({
    scan: async () => [
      { ssid: "First", ssid_hex: "4669727374", secured: false, rssi: -40 },
      { ssid: "Second", ssid_hex: "5365636f6e64", secured: false, rssi: -50 },
    ],
    test: async () => {
      if (testFails) throw new Error("Replacement failed");
      return { remaining_seconds: 600, ipv4: "192.0.2.2" };
    },
    cancelTest: async () => {
      if (++cancelAttempts === 1) throw new Error("temporary failure");
      if (cancelAttempts === 3) await new Promise(resolve => { completeCancel = resolve; });
    },
    ready: () => true,
    supported: () => true,
    changed: () => notifications++,
  });
  form.update({ wireless: {
    ssid: "", wifi_enabled: false, password_configured: false, ble_enabled: false,
    ble_key_configured: false,
  } });

  const wifi = document.querySelector("#direct-settings-wifi");
  const dialog = document.querySelector("#direct-wifi-dialog");
  wifi.focus();
  wifi.value = "configure";
  wifi.dispatchEvent(new Event("input", { bubbles: true }));
  check(dialog.open, "Wi-Fi dialog did not open");
  check(dialog.contains(document.activeElement), "focus did not move into the Wi-Fi dialog");
  document.querySelector("#direct-wifi-scan").click();
  await waitFor(() => document.querySelector("#direct-wifi-networks").children.length === 2, "scan did not finish");
  const networks = document.querySelector("#direct-wifi-networks").children;
  networks[0].click();
  networks[1].click();
  check(networks[0].getAttribute("aria-pressed") === "false"
    && networks[1].getAttribute("aria-pressed") === "true", "selected network state is incorrect");
  check(!networks[1].hasAttribute("role"), "network choice overrides native button semantics");
  document.querySelector("#direct-wifi-other").click();
  check(networks[1].getAttribute("aria-pressed") === "false", "manual selection kept a scanned network selected");
  const ssid = document.querySelector("#direct-wifi-ssid");
  ssid.value = "browser-check";
  ssid.dispatchEvent(new Event("input", { bubbles: true }));
  document.querySelector("#direct-wifi-connect").click();
  await waitFor(() => !dialog.open, "Wi-Fi test did not finish and close the dialog");
  check(document.activeElement === wifi, "focus was not restored after Wi-Fi test");
  check(form.canSave(), "successful Wi-Fi test should allow saving");

  wifi.focus();
  wifi.value = "configure";
  wifi.dispatchEvent(new Event("input", { bubbles: true }));
  testFails = true;
  ssid.value = "replacement";
  ssid.dispatchEvent(new Event("input", { bubbles: true }));
  document.querySelector("#direct-wifi-connect").click();
  await waitFor(() => document.querySelector("#direct-wifi-status").textContent.includes("Replacement failed"),
    "failed replacement was not reported");
  check(!form.canSave(), "a failed replacement left the old tested pair saveable");
  check(document.querySelector("#direct-wireless-summary").textContent === form.saveBlockReason(),
    "failed staging does not show its Save blocker");
  testFails = false;
  const cancel = new Event("cancel", { cancelable: true });
  dialog.dispatchEvent(cancel);
  await waitFor(() => document.querySelector("#direct-wireless-summary").textContent.includes("temporary failure"),
    "failed cancellation was not reported");
  check(cancel.defaultPrevented && dialog.open, "failed keyboard cancellation closed the dialog");
  check(!form.canSave(), "saving remained enabled after cancellation failed");
  check(document.querySelector("#direct-wifi-cancel").textContent === "Retry clearing test", "retry is not offered");

  document.querySelector("#direct-wifi-cancel").click();
  await waitFor(() => !dialog.open, "retry did not close the dialog");
  check(cancelAttempts === 2, "cancellation retry was not attempted");
  check(form.canSave(), "saving remained blocked after cancellation succeeded");
  check(document.activeElement === wifi, "focus was not restored after cancellation retry");
  wifi.value = "configure";
  wifi.dispatchEvent(new Event("input", { bubbles: true }));
  ssid.value = "tested";
  ssid.dispatchEvent(new Event("input", { bubbles: true }));
  document.querySelector("#direct-wifi-connect").click();
  await waitFor(() => !form.operationBusy() && form.request()?.use_tested_wifi, "second test did not finish");
  wifi.blur();
  wifi.focus();
  wifi.value = "0";
  wifi.dispatchEvent(new Event("input", { bubbles: true }));
  await waitFor(() => Boolean(completeCancel), "cancellation did not start");
  form.reset();
  const before = notifications;
  completeCancel();
  await new Promise(resolve => setTimeout(resolve, 0));
  check(!dialog.open, "obsolete cancellation reopened the dialog");
  check(notifications === before, "obsolete cancellation changed the dashboard");
  form.dispose();
});

/** Load the production page with its entry script replaced by `script`; returns the frame. */
const loadDashboard = async script => {
  const html = await (await fetch("../../web/index.html")).text();
  const content = new DOMParser().parseFromString(html, "text/html");
  for (const asset of content.querySelectorAll("link[href]")) {
    asset.href = new URL(asset.getAttribute("href"), new URL("../../web/", location.href)).href;
  }
  content.querySelector("script").src = new URL(script, location.href).href;
  const frame = document.createElement("iframe");
  frame.style.width = "1000px";
  frame.style.height = "800px";
  frame.srcdoc = `<!doctype html>${content.documentElement.outerHTML}`;
  document.body.append(frame);
  return frame;
};

const withDashboardFixture = async action => {
  const frame = await loadDashboard("./fixture.mjs");
  try {
    await waitFor(() => frame.contentWindow.directFixture, "dashboard fixture did not initialize");
    await action(frame.contentWindow.directFixture, frame.contentDocument);
  } finally {
    frame.contentWindow.directFixture?.dispose();
    frame.remove();
  }
};

await run("fake WebHID board connects, reports and saves through the production entry point", async () => {
  const frame = await loadDashboard("./webhid.mjs");
  try {
    await waitFor(() => frame.contentWindow.directHid?.loaded, "WebHID fixture did not load app.mjs");
    const page = frame.contentDocument;
    const hid = frame.contentWindow.directHid;
    page.querySelector("#usb-open").click();
    const connect = page.querySelector("#usb-connect");
    await waitFor(() => !connect.disabled, "USB connect did not become available");
    connect.click();
    await waitFor(() => page.querySelector("#connection").dataset.state === "connected", "board did not connect");
    check(JSON.stringify(hid.requests.map(request => request.filters)) === JSON.stringify(
      [[{ vendorId: 0xcafe, usagePage: 0xff00, usage: 1, productId: 0x4021 }]]), "chooser filter is not 0xCAFE:0x4021");
    check(page.querySelector("#product-name").textContent.includes("ZephyrForge"), "product name is not ZephyrForge");
    check(page.querySelector("#board-model").textContent.includes("ESP32-S3"), "board model is not ESP32-S3");
    check(!page.querySelector("#settings-clock"), "clock is configured at build time");
    hid.reports();
    await waitFor(() => page.querySelector("#uptime").textContent !== "--", "telemetry input report was not shown");
    await waitFor(() => page.querySelector("#memory-filesystem").textContent === "FAT32",
      "storage input report was not shown");
    await waitFor(() => page.querySelector("#direct-wifi-state").textContent.includes("browser-check"),
      "cached Wi-Fi credentials were not shown");
    const opener = page.querySelector("#settings-open");
    check(!opener.disabled, "connected board did not enable the Device information control");
    opener.focus();
    opener.click();
    check(page.querySelector("#settings-dialog").open, "Device information did not open settings");
    page.activeElement.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true }));
    check(!page.querySelector("#settings-dialog").open && page.activeElement === opener,
      "closing settings did not restore focus");
    opener.click();
    check(page.querySelector(".identity + .pin-map-disclosure"), "pin configuration is not below device information");
    check(page.querySelector('[aria-labelledby="runtime-title"] .section-heading #settings-reboot'),
      "reboot is not beside live diagnostics");
    hid.reports();
    const bluetooth = page.querySelector("#direct-settings-ble");
    bluetooth.value = "1";
    bluetooth.dispatchEvent(new Event("change"));
    await Promise.resolve();
    page.querySelector("#settings-save").click();
    page.querySelector("#confirm-configuration").click();
    await waitFor(() => page.querySelector("#settings-note").textContent.includes("Invalid wireless configuration"),
      "enabling Bluetooth without a credential was not rejected");
    check(hid.sent.length === 0, "invalid radio override sent a control command");
    hid.reports();
    bluetooth.value = "0";
    bluetooth.dispatchEvent(new Event("change"));
    const wifi = page.querySelector("#direct-settings-wifi");
    wifi.focus();
    wifi.value = "0";
    wifi.dispatchEvent(new Event("input", { bubbles: true }));
    wifi.dispatchEvent(new Event("change"));
    await Promise.resolve();
    page.querySelector("#settings-save").click();
    page.querySelector("#confirm-configuration").click();
    await waitFor(() => page.querySelector("#settings-note").textContent.includes("Settings saved"),
      "save did not complete");
    check(hid.sent.map(report => report[3]).join(",") === "6,5", "save did not clear Wi-Fi then save exactly once");
    check(hid.sent[0].slice(5).every(byte => byte === 0), "forget request did not clear the SSID");
    const save = hid.sent.find(report => report[3] === 5);
    check(save?.length === 69 && save[1] === 2 && save[4] === 0 && save.slice(5).every(byte => byte === 0),
      "save did not send a version-2 zero-argument request");
    check(page.querySelector("#settings-reboot").disabled, "save did not block writes while rebooting");
  } finally { frame.remove(); }
});

await run("storage controls and benchmark dialog follow fresh board status", async () => {
  await withDashboardFixture(async (fixture, page) => {
    const state = fixture.client.state;
    fixture.patch({ hardware: { ...state.hardware, capabilities: state.hardware.capabilities | 32 },
      freshness: { ...state.freshness, 11: "fresh" },
      self_test: { active: true, state: "reading", progress_percent: 75, target_bytes: 1048576,
        written_bytes: 1048576, read_bytes: 524288, write_bytes_per_second: 1048576,
        read_bytes_per_second: 524288, mismatch_count: 0 } });
    const opener = page.querySelector("#storage-open");
    await waitFor(() => !opener.disabled, "storage diagnostics did not become available");
    opener.focus();
    opener.click();
    const dialog = page.querySelector("#benchmark-dialog");
    check(dialog.open, "storage did not open benchmark dialog");
    check(page.querySelector("#benchmark-percent").textContent === "75.0%", "benchmark progress is incorrect");
    check(page.querySelector("#benchmark-read-bytes").textContent === "0.5 / 1.0 MiB",
      "benchmark read progress is incorrect");
    page.defaultView.frameElement.style.width = "320px";
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    check(dialog.scrollWidth <= dialog.clientWidth, "benchmark dialog overflows a narrow viewport");
    page.querySelector("#benchmark-close").click();
    check(!dialog.open, "benchmark dialog did not close");
    check(page.activeElement === opener, "benchmark focus did not return to Storage");
  });
});

await run("save completion preserves newer drafts", async () => {
  for (const outcome of ["resolve", "reject"]) {
    await withDashboardFixture(async (fixture, page) => {
      let resolveSave, rejectSave;
      fixture.client.saveConfiguration = () => new Promise((resolve, reject) => {
        resolveSave = resolve;
        rejectSave = reject;
      });
      await Promise.resolve();
      const bluetooth = page.querySelector("#direct-settings-ble");
      bluetooth.value = "1";
      bluetooth.dispatchEvent(new Event("change"));
      await Promise.resolve();
      page.querySelector("#settings-save").click();
      page.querySelector("#confirm-configuration").click();
      check(resolveSave, `${outcome}: save did not start`);
      await fixture.client.disconnect();
      await Promise.resolve();
      await fixture.ready();
      page.querySelector("#direct-settings-ble").value = "1";
      page.querySelector("#direct-settings-ble").dispatchEvent(new Event("change"));
      if (outcome === "reject") rejectSave(new Error("Old save failed"));
      else resolveSave(null);
      await new Promise(resolve => setTimeout(resolve, 0));
      check(page.querySelector("#direct-settings-ble").value === "1", `${outcome}: a newer draft was cleared`);
      const note = page.querySelector("#settings-note").textContent;
      check(!/Settings saved|Old save failed/.test(note), `${outcome}: obsolete save changed the UI`);
    });
  }
});


await run("telemetry bursts coalesce and avoid unchanged connection-label writes", async () => {
  await withDashboardFixture(async (fixture, page) => {
    const times = [];
    const label = page.querySelector("#connection-label");
    let labelWrites = 0;
    const observer = new MutationObserver(records => { labelWrites += records.length; });
    observer.observe(label, { childList: true, characterData: true, subtree: true });
    const uptime = page.querySelector("#uptime");
    let updates = 0;
    const telemetryObserver = new MutationObserver(records => { updates += records.length; });
    telemetryObserver.observe(uptime, { childList: true, characterData: true, subtree: true });
    let provisioningWrites = 0;
    const provisioningObserver = new MutationObserver(records => { provisioningWrites += records.length; });
    for (const id of ["direct-wireless-summary", "direct-wifi-status"]) {
      provisioningObserver.observe(page.querySelector(`#${id}`),
        { childList: true, characterData: true, subtree: true });
    }
    try {
      for (let index = 0; index < 60; index++) {
        const start = performance.now();
        for (let burst = 0; burst < 3; burst++) fixture.telemetry((index * 3 + burst) * 1000);
        await new Promise(resolve => setTimeout(resolve, 0));
        if (index >= 10) times.push(performance.now() - start);
      }
      check(updates === 60, `180 telemetry events caused ${updates} uptime writes rather than 60`);
      check(labelWrites === 0, "unchanged connection labels were rewritten");
      check(provisioningWrites === 0, "unchanged provisioning feedback was rewritten");
      times.sort((a, b) => a - b);
      results.dataset.dashboardMedianMs = times[Math.floor(times.length / 2)].toFixed(2);
      results.dataset.dashboardP95Ms = times[Math.floor(times.length * 0.95)].toFixed(2);
    } finally { observer.disconnect(); telemetryObserver.disconnect(); provisioningObserver.disconnect(); }
  });
});

results.dataset.complete = "true";
