#!/usr/bin/env python3
"""Reconcile resolved firmware components with distribution notices and decisions."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys


def file_hash(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()

def notice_path(workspace, component_path, relative):
    root = (workspace / component_path).resolve()
    source = (root / relative).resolve()
    if not root.is_relative_to(workspace.resolve()) or not source.is_relative_to(root):
        raise ValueError("Component notice path escapes its source tree")
    return source


def inventory(inputs, policy, workspace, selected):
    entries = []
    issues = []
    for component in inputs["dependencies"]:
        name = component["name"]
        decision = policy.get(name)
        entry = {"name": name, "revision": component["revision"], "url": component.get("url"),
                 "selected": name in selected, "notices": [], "blobs": component["blobs"]}
        if decision is None or decision["revision"] != component["revision"]:
            issues.append(f"{name}: component or revision has no distribution decision")
        else:
            entry["decision"] = decision["decision"]
            source = notice_path(workspace, component["path"], decision["notice"])
            if not source.is_file() or source.stat().st_size == 0:
                issues.append(f"{name}: required upstream notice is missing")
            else:
                entry["notices"].append({"path": source.relative_to(workspace).as_posix(),
                                         "sha256": file_hash(source)})
            if name in selected and decision["decision"] == "vendor-binary-distribution-review-required":
                issues.append(f"{name}: vendor binary distribution terms require maintainer confirmation")
        for blob in component["blobs"]:
            source = notice_path(workspace, component["path"], blob["license_path"])
            if not source.is_file() or source.stat().st_size == 0:
                issues.append(f"{name}: required blob notice is missing: {blob['license_path']}")
            else:
                notice = {"path": source.relative_to(workspace).as_posix(), "sha256": file_hash(source)}
                if notice not in entry["notices"]:
                    entry["notices"].append(notice)
        entries.append(entry)
    missing = selected - {entry["name"] for entry in entries}
    issues.extend(f"{name}: selected component absent from build inputs" for name in sorted(missing))
    return {"schema_version": 1, "scope": "resolved-component inventory, not file-level license certification",
            "components": entries, "issues": issues}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inputs", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--board", required=True)
    parser.add_argument("--storage", required=True)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--toolchain", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--licenses", type=Path, required=True)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    policy = json.loads(Path(__file__).with_name("components.json").read_text())
    selected = {"zephyr"}
    selected.update({"hal_espressif", "mbedtls"} if args.board.startswith("esp32") else {"hal_rpi_pico", "cmsis_6"})
    if args.storage != "none":
        selected.add("fatfs")
    if args.board in ("pico_w", "pico2_w") and "CONFIG_ZF_WIFI=y" in args.config.read_text().splitlines():
        selected.add("hal_infineon")
    inputs = json.loads(args.inputs.read_text())
    if args.strict and (not inputs.get("conformant") or not inputs.get("sdk", {}).get("archives_verified")):
        raise ValueError("Release dependency receipt does not confirm verified inputs")
    result = inventory(inputs, policy, args.workspace, selected)
    for issue in result["issues"]:
        print(f"{'Error' if args.strict else 'Warning'}: {issue}", file=sys.stderr)
    if (args.strict and result["issues"]) or any(
            "vendor binary distribution" in issue for issue in result["issues"]):
        raise ValueError("Unresolved component distribution obligations block release packaging")
    for component in result["components"]:
        if not component["selected"]:
            continue
        for notice in component["notices"]:
            source = args.workspace / notice["path"]
            destination = args.licenses / notice["path"]
            destination.parent.mkdir(parents=True, exist_ok=True)
            if source.name == "ff.c":
                text = source.read_text()
                destination.write_text(text[:text.index("*/") + 2] + "\n")
            else:
                shutil.copyfile(source, destination)
    sdk_notices = args.sdk / "gnu" / args.toolchain / "share/licenses"
    if not sdk_notices.is_dir():
        raise ValueError(f"SDK runtime license directory missing: {sdk_notices}")
    copied = []
    for source in sorted(sdk_notices.rglob("*")):
        if source.is_file() and source.name.lower().startswith(("license", "copying", "notice", "copyright")):
            relative = source.relative_to(sdk_notices)
            destination = args.licenses / "sdk" / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, destination)
            copied.append({"path": relative.as_posix(), "sha256": file_hash(source)})
    if not copied:
        raise ValueError("No SDK runtime license notices found")
    result["sdk_runtime_notices"] = copied
    args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as error:
        raise SystemExit(f"Error: {error}") from error
