#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
staging="$root/build/release-wheel-source"
rm -rf "$staging"
rm -f "$root"/dist/*.whl
mkdir -p "$staging"
cp -R "$root/host/python/." "$staging/"
cp "$root/LICENSE" "$staging/LICENSE"
rm -rf "$staging/src/zephyrforge/web"
mkdir -p "$staging/src/zephyrforge/web"
cp -R "$root/host/web/src/." "$staging/src/zephyrforge/web/"
python -m pip wheel --disable-pip-version-check --no-deps "$staging" --wheel-dir "$root/dist"
shopt -s nullglob
wheels=("$root"/dist/*.whl)
((${#wheels[@]})) || {
  printf 'Error: wheel build produced no distribution.\n' >&2
  exit 1
}
for wheel in "${wheels[@]}"; do
  python "$root/tools/release/internal/normalize-archive.py" zip "$wheel"
done
