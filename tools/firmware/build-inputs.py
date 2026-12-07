#!/usr/bin/env python3
"""Record dependency content and verify the inputs of release builds."""

import argparse
import base64
import csv
import hashlib
import importlib.metadata
import io
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def git(path, *args, env=None):
    return subprocess.check_output(
        ["git", "-c", "core.filemode=true", "-C", str(path), *args], env=env, stderr=subprocess.PIPE
    )


def expected_diff(path, revision, patches):
    with tempfile.TemporaryDirectory(prefix="zf-patch-index-") as temporary:
        env = {**os.environ, "GIT_INDEX_FILE": str(Path(temporary) / "index")}
        git(path, "read-tree", revision, env=env)
        for patch in patches:
            git(path, "apply", "--cached", str(patch), env=env)
        return git(path, "diff", "--cached", "--no-ext-diff", "--no-textconv",
                   "--binary", "--full-index", revision, env=env)


def dependency(path, name, revision, patches):
    import yaml

    expected = git(path, "rev-parse", f"{revision}^{{commit}}").decode().strip()
    head = git(path, "rev-parse", "HEAD").decode().strip()
    actual = git(path, "diff", "--no-ext-diff", "--no-textconv", "--binary", "--full-index", expected)
    approved = expected_diff(path, expected, patches)
    issues = []
    if head != expected:
        issues.append(f"{name}: HEAD does not match the resolved manifest")
    if actual != approved:
        issues.append(f"{name}: source differs from the resolved commit plus approved patches")
    untracked = git(path, "ls-files", "--others", "--exclude-standard", "-z").split(b"\0")
    for relative in filter(None, untracked):
        issues.append(f"{name}: untracked input {os.fsdecode(relative)}")

    metadata = path / "zephyr/module.yml"
    module = yaml.safe_load(metadata.read_text()) if metadata.is_file() else {}
    blobs = []
    declared = set()
    for blob in (module or {}).get("blobs", []):
        relative = Path("zephyr/blobs") / blob["path"]
        source = path / relative
        declared.add(relative.as_posix())
        if source.is_file():
            actual_hash = digest(source)
            blobs.append({"path": relative.as_posix(), "sha256": actual_hash,
                          "expected_sha256": blob["sha256"], "license_path": blob["license-path"]})
            if actual_hash != blob["sha256"]:
                issues.append(f"{name}: blob checksum mismatch: {relative}")
    ignored = git(path, "ls-files", "--others", "--ignored", "--exclude-standard", "-z").split(b"\0")
    for item in filter(None, ignored):
        relative = Path(os.fsdecode(item))
        if relative.as_posix() in declared or "__pycache__" in relative.parts or relative.suffix in (".pyc", ".pyo"):
            continue
        # Twister's generated parser is not consumed by firmware builds.
        if name == "zephyr" and relative.as_posix() == "scripts/pylib/twister/parsetab.py":
            continue
        issues.append(f"{name}: undeclared ignored input {relative}")
    return {"name": name, "path": str(path), "revision": expected, "head": head,
            "approved_diff_sha256": hashlib.sha256(approved).hexdigest(),
            "actual_diff_sha256": hashlib.sha256(actual).hexdigest(),
            "blobs": blobs, "issues": issues}


def verify_archive(archive, sdk, prefix=""):
    with tarfile.open(archive, "r:xz") as bundle:
        for member in bundle:
            relative = Path(member.name)
            if prefix:
                relative = relative.relative_to(prefix)
            if relative.is_absolute() or ".." in relative.parts:
                raise ValueError(f"Unsafe SDK archive member: {member.name}")
            destination = sdk / relative
            if member.isdir():
                continue
            if member.issym():
                if not destination.is_symlink() or os.readlink(destination) != member.linkname:
                    raise ValueError(f"SDK symlink differs from verified archive: {relative}")
            elif member.isfile() or member.islnk():
                source = bundle.extractfile(member)
                if source is None or not destination.is_file():
                    raise ValueError(f"SDK file missing: {relative}")
                with source:
                    expected = hashlib.file_digest(source, "sha256").hexdigest()
                if digest(destination) != expected:
                    raise ValueError(f"SDK file differs from verified archive: {relative}")
                if member.mode & 0o111 and not os.access(destination, os.X_OK):
                    raise ValueError(f"SDK executable permission missing: {relative}")
            else:
                raise ValueError(f"Unsupported SDK archive member: {member.name}")


def sdk_identity(sdk, toolchain, checksums, cache, strict, listing=None):
    content = hashlib.sha256()
    directories = [sdk / "gnu" / toolchain, sdk / "cmake"]
    host_tools = (sdk / "hosttools" / "sysroots").is_dir()
    if host_tools:
        directories.append(sdk / "hosttools")
    elif strict:
        raise ValueError("Release SDK host-tool directory is missing")
    else:
        print("Warning: SDK host tools absent; development receipt covers compiler and CMake content only",
              file=sys.stderr)
    for directory in directories:
        if not directory.is_dir():
            raise ValueError(f"Required SDK directory missing: {directory}")
        for path in sorted(directory.rglob("*")):
            relative = path.relative_to(sdk).as_posix()
            # The build may byte-compile bundled helper scripts; generated bytecode is not an SDK input.
            if "__pycache__" in path.parts or path.suffix in (".pyc", ".pyo"):
                continue
            if path.is_symlink():
                value = "symlink:" + os.readlink(path)
            elif path.is_file():
                value = digest(path)
            else:
                continue
            content.update(f"{relative}\0{value}\n".encode())
            if listing is not None:
                listing.write(f"{relative}\t{value}\n")
    archives = []
    if strict:
        architecture = platform.machine()
        names = [f"zephyr-sdk-1.0.1_linux-{architecture}_minimal.tar.xz",
                 f"toolchain_gnu_linux-{architecture}_{toolchain}.tar.xz"]
        allowed = {name: value for value, name in (line.split() for line in checksums.read_text().splitlines())}
        cache.mkdir(parents=True, exist_ok=True)
        for name in names:
            if name not in allowed:
                raise ValueError(f"No pinned SDK archive for {architecture}/{toolchain}")
            archive = cache / name
            if not archive.is_file():
                with tempfile.NamedTemporaryFile(dir=cache, delete=False) as temporary:
                    temporary_path = Path(temporary.name)
                try:
                    url = f"https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/{name}"
                    with urllib.request.urlopen(url, timeout=60) as source, temporary_path.open("wb") as destination:
                        shutil.copyfileobj(source, destination)
                    if digest(temporary_path) != allowed[name]:
                        raise ValueError(f"Downloaded SDK archive checksum mismatch: {name}")
                    temporary_path.replace(archive)
                finally:
                    temporary_path.unlink(missing_ok=True)
            if digest(archive) != allowed[name]:
                raise ValueError(f"Cached SDK archive checksum mismatch: {name}")
            destination = sdk / "gnu" if name.startswith("toolchain_gnu_") else sdk
            verify_archive(archive, destination, "zephyr-sdk-1.0.1" if name.startswith("zephyr-sdk") else "")
            archives.append({"name": name, "sha256": allowed[name]})
    return {"content_sha256": content.hexdigest(), "host_tools_present": host_tools,
            "archives_verified": strict, "archives": archives}


def tooling_issues(lock):
    canonical = lambda name: re.sub(r"[-_.]+", "-", name).lower()
    expected = {canonical(name): version for name, version in
                re.findall(r"^([\w.-]+)(?:\[[^]]+\])?==([^\s\\]+)", lock.read_text(), re.MULTILINE)}
    actual = {canonical(dist.metadata["Name"]): dist.version for dist in importlib.metadata.distributions()}
    return [f"Python tooling differs from hash lock: {name}=={actual.get(name, 'missing')}"
            for name in sorted(expected.keys() | actual.keys()) if expected.get(name) != actual.get(name)]

def tooling_contents():
    entries = []
    issues = []
    for dist in sorted(importlib.metadata.distributions(), key=lambda item: item.metadata["Name"].lower()):
        content = hashlib.sha256()
        record = dist.read_text("RECORD")
        if record is None:
            issues.append(f"Python distribution has no file inventory: {dist.metadata['Name']}")
            continue
        # Distribution.files can filter missing files out; the raw RECORD must retain them.
        for entry, recorded_hash, _ in sorted(csv.reader(io.StringIO(record))):
            if not recorded_hash:
                continue
            algorithm, expected = recorded_hash.split("=", 1)
            source = Path(dist.locate_file(entry))
            if not source.is_file():
                issues.append(f"Python distribution file missing: {dist.metadata['Name']}/{entry}")
                continue
            with source.open("rb") as stream:
                actual = base64.urlsafe_b64encode(
                    hashlib.file_digest(stream, algorithm).digest()).rstrip(b"=").decode()
            if actual != expected:
                issues.append(f"Python distribution file changed: {dist.metadata['Name']}/{entry}")
            content.update(f"{entry}\0{actual}\n".encode())
        entries.append({"name": dist.metadata["Name"], "version": dist.version,
                        "installed_content_sha256": content.hexdigest()})
    return entries, issues


def main():
    from west.manifest import Manifest

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--toolchain", required=True)
    parser.add_argument("--ssh-authorized-key", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    manifest = Manifest.from_topdir(topdir=args.workspace)
    dependencies = []
    for project in manifest.projects:
        if project.name == "manifest":
            continue
        patches = sorted((args.root / "patches/zephyr/v4.5.0").glob("*.patch")) if project.name == "zephyr" else []
        entry = dependency(Path(project.abspath), project.name, project.revision, patches)
        entry["path"] = project.path
        entry["url"] = project.url
        dependencies.append(entry)
    issues = [issue for entry in dependencies for issue in entry["issues"]]
    issues.extend(tooling_issues(args.root / "tools/firmware/requirements.lock"))
    tooling, content_issues = tooling_contents()
    issues.extend(content_issues)
    if issues:
        for issue in issues:
            print(f"{'Error' if args.strict else 'Warning'}: {issue}", file=sys.stderr)
        if args.strict:
            raise ValueError("Release dependencies/tooling do not match approved inputs")
    # The per-file listing lets the build report which SDK file changed when the receipt inputs drift.
    with args.output.with_suffix(".sdk-files").open("w") as listing:
        identity = sdk_identity(args.sdk, args.toolchain, args.root / "tools/firmware/sdk-1.0.1.sha256",
                                args.root / "build/sdk-cache", args.strict, listing)
    receipt = {"schema_version": 1, "conformant": not issues, "dependencies": dependencies,
               "sdk": identity, "tooling": tooling, "issues": issues}
    if args.ssh_authorized_key is not None:
        receipt["ssh_authorized_key_sha256"] = digest(args.ssh_authorized_key)
    args.output.write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"Error: {error}") from error
