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
      : memory.cleanup_required ? "Storage cleanup failed; power-cycle the board or recover the card before retrying."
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
    const status = state.connected && state.freshness?.[REPORT.BENCHMARK] === "fresh" ? state.self_test : null;
    queryElement("#benchmark-controls").hidden = !((state.hardware?.capabilities ?? 0) & CAP.SELF_TEST);
    const rate = value => value == null || !Number.isFinite(value) || value < 0
      ? "--" : `${(value / 1024 ** 2).toFixed(2)} MiB/s`;
    const amount = (value, target) => value == null || target == null || !Number.isFinite(value)
      || !Number.isFinite(target) || target <= 0 || value < 0 || value > target ? "--"
      : `${(value / 1024 ** 2).toFixed(1)} / ${(target / 1024 ** 2).toFixed(1)} MiB`;
    const states = { idle: "Ready", queued: "Queued", preparing: "Preparing", writing: "Writing",
      reading: "Reading and verifying", cleanup: "Cleaning up", passed: "Completed", failed: "Failed",
      cancelled: "Cancelled" };
    const percent = status?.progress_percent;
    const progress = queryElement("progress#benchmark-progress");
    const hasProgress = status && status.target_bytes > 0 && Number.isFinite(percent) && percent >= 0 && percent <= 100;
    if (hasProgress) progress.value = percent;
    else progress.removeAttribute("value");
    setText({
      "benchmark-state": status ? states[status.state] ?? "Unknown state" : "Waiting for fresh status",
      "benchmark-percent": hasProgress ? `${(Math.floor(percent * 10) / 10).toFixed(1)}%` : "--",
      "benchmark-write": rate(status?.write_bytes_per_second),
      "benchmark-read": rate(status?.read_bytes_per_second),
      "benchmark-written": amount(status?.written_bytes, status?.target_bytes),
      "benchmark-read-bytes": amount(status?.read_bytes, status?.target_bytes),
      "benchmark-result": !status ? "Waiting for fresh status"
        : status.error ? `Error ${status.error}; filesystem ${status.filesystem_result}`
        + (status.file_remains ? "; EFTEST.BIN may remain" : "")
        : status.active ? "Test in progress"
          : status.state === "idle" || status.state === "queued" ? "No result yet"
            : status.state === "failed" ? "Failed; error details unavailable"
              : `${status.mismatch_count} mismatched bytes` + (status.file_remains ? "; EFTEST.BIN may remain" : ""),
    });
  };
}
