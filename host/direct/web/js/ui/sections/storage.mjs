// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

import { CAP, REPORT } from "../../protocol/constants.mjs";
import { queryElement, setText } from "../dom.mjs";

function formatBytes(bytes) {
  const gibibytes = bytes / 1024 ** 3;
  return gibibytes >= 1 ? `${gibibytes.toFixed(2)} GiB`
    : bytes < 1048576 ? `${(bytes / 1024).toFixed(1)} KiB` : `${(bytes / 1024 ** 2).toFixed(2)} MiB`;
}

function formatManufacturer(manufacturer) {
  if (!manufacturer) return "--";
  const id = manufacturer.id;
  if (!Number.isInteger(id) || id < 0 || id > 0xff) return "Unknown manufacturer";
  const names = { 0x03: "SanDisk", 0x41: "Kingston" };
  return `${names[id] ?? "Unknown manufacturer"} (0x${id.toString(16).padStart(2, "0")})`;
}

/**
 * @brief Card, filesystem and USB-drive text. Retained card details are display-only; they never participate in
 * operation eligibility.
 */
export function deriveStorageViewModel(state, previous = {}) {
  const stale = state.freshness?.[REPORT.STORAGE] === "stale" || !state.memory;
  const current = state.connected && !stale ? state.memory : null;
  let memory = current;
  let filesystemFormat = state.filesystem_format;
  const detected = state.connected && memory && memory.sample_valid !== false
    ? memory.presence_known === true ? memory.present === true : memory.initialized === true
    : state.connected ? previous.detected ?? false : false;
  const busy = memory?.configured && memory.sample_valid === false;
  const details = memory?.sample_valid && memory.initialized
    ? { memory, filesystemFormat } : (busy || stale) && state.connected ? previous.details : null;
  const benchmarking = state.connected && state.freshness?.[REPORT.BENCHMARK] === "fresh" && state.self_test?.active;
  const label = benchmarking ? "Busy (benchmarking)" : stale && details ? "Waiting for storage status"
    : busy ? "Busy" : memory?.initialized
    ? filesystemFormat && filesystemFormat !== "unknown" ? "Ready" : "Not mounted"
    : memory?.configured ? "Not initialized" : "Unavailable";
  const note = !memory ? details ? "Showing last-known card details; waiting for fresh storage status."
    : "Waiting for fresh storage status."
    : !memory.sample_valid ? "" : !memory.configured ? "No SD-card transport configured"
      : memory.presence_known && !memory.present
        ? "No card detected. Check card insertion and SD-card wiring."
        : memory.present && !memory.initialized
          ? "Card detected but not initialized; check UART logs and SD-card wiring."
          : memory.initialized
            ? filesystemFormat && filesystemFormat !== "unknown" ? ""
              : "Card initialized but filesystem not mounted; check UART logs."
            : "No card mounted; check card insertion and SD-card wiring.";
  if ((busy || stale) && details) ({ memory, filesystemFormat } = details);
  const manufacturer = memory?.manufacturer;
  const filesystemLabels = { unknown: "Unknown", fat12: "FAT12", fat16: "FAT16", fat32: "FAT32", exfat: "exFAT" };
  return {
    retained: { detected, details },
    hidden: !(detected || current?.msc?.enabled || current?.msc?.transition_pending),
    text: {
      "memory-state": current?.msc?.transition_pending ? "Changing ownership"
        : current?.msc?.enabled ? "USB drive" : label,
      "memory-note": current?.msc?.transition_pending ? "Waiting for storage handoff."
        : current?.msc?.enabled ? "Safely eject in Linux/Windows before returning the card to firmware."
          : current?.msc?.request_rejected
            ? "Storage handoff failed or the card changed. Check UART logs and retry explicitly."
            : note,
      "memory-speed": memory?.sample_valid !== false && memory?.initialized && memory?.bus_clock_hz
        ? `${(memory.bus_clock_hz / 1_000_000).toLocaleString(undefined, { maximumFractionDigits: 3 })} MHz` : "--",
      "memory-size": memory?.capacity_bytes ? formatBytes(memory.capacity_bytes) : "--",
      "memory-filesystem": filesystemLabels[filesystemFormat] ?? "Unknown",
      "memory-manufacturer": formatManufacturer(manufacturer),
      "memory-product": manufacturer
        ? `${manufacturer.product_name} rev ${manufacturer.product_revision} · ${manufacturer.manufacture_year}-`
          + String(manufacturer.manufacture_month).padStart(2, "0") : "--",
      "memory-serial": manufacturer ? manufacturer.serial_number.toString(16).padStart(8, "0") : "--",
    },
  };
}

/** @brief Create the storage renderer; retained card details never imply current readiness. */
export function createStorageSection() {
  let previous = {};
  return state => {
    const model = deriveStorageViewModel(state, state.connected ? previous : {});
    previous = model.retained;
    setText(model.text);
    queryElement("#memory-note").hidden = !model.text["memory-note"];
    queryElement('[aria-labelledby="memory-title"]').hidden = model.hidden;
    const status = state.freshness?.[REPORT.BENCHMARK] === "fresh" ? state.self_test : null;
    const benchmarkSupported = Boolean((state.hardware?.capabilities ?? 0) & CAP.SELF_TEST);
    queryElement("button#benchmark-open").hidden = !benchmarkSupported;
    queryElement("#storage-title-plain").hidden = benchmarkSupported;
    queryElement("#benchmark-summary").hidden = !benchmarkSupported || status?.state === "passed";
    queryElement("#benchmark-controls").hidden = !benchmarkSupported;
    const progressPercent = typeof status?.progress_percent === "number" && Number.isFinite(status.progress_percent)
      ? status.progress_percent : null;
    const progress = queryElement("progress#benchmark-progress");
    progress.hidden = progressPercent === null;
    queryElement("#benchmark-progress-row").hidden = progressPercent === null;
    if (progressPercent !== null) progress.value = progressPercent;
    const progressText = progressPercent === null ? null : `${progressPercent.toFixed(1)}%`;
    const rate = value => value == null ? "--" : `${(value / 1024 ** 2).toFixed(2)} MiB/s`;
    setText({
      "benchmark-summary": !status ? "Waiting for fresh status"
        : status.active ? `Running · ${progressText ?? "--"}`
          : status.state === "idle" ? "Not run" : status.state ?? "Complete",
      "benchmark-progress-label": progressText ?? "--",
      "benchmark-state": status ? `${status.state} (${progressText ?? "--"})`
        : "Waiting for fresh status",
      "benchmark-write": rate(status?.write_bytes_per_second),
      "benchmark-read": rate(status?.read_bytes_per_second),
      "benchmark-result": status?.error ? `Error ${status.error}; filesystem ${status.filesystem_result}`
        + (status.file_remains ? "; EFTEST.BIN may remain" : "")
        : status ? `${status.mismatch_count} mismatched bytes` : "--",
    });
  };
}
