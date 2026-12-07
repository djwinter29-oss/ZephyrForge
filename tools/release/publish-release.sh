#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong
set -euo pipefail
export LC_ALL=C

: "${RELEASE_TAG:?RELEASE_TAG is required}"
: "${RELEASE_VERSION:?RELEASE_VERSION is required}"
: "${SOURCE_SHA:?SOURCE_SHA is required}"
: "${RELEASE_BODY:?RELEASE_BODY is required}"

if [[ ! "$SOURCE_SHA" =~ ^[0-9a-f]{40}$ ]]; then
  printf 'Error: invalid source commit for release publication.\n' >&2
  exit 1
fi

packages=build/packages
state="$packages/release-state.json"
verify_dir=build/release-asset-check
mkdir -p "$packages"
rm -rf "$verify_dir"
mkdir -p "$verify_dir"

release_tags="$(gh release list --limit 1000 --json tagName --jq '.[].tagName')"
if printf '%s\n' "$release_tags" | grep -Fxq "$RELEASE_TAG"; then
  gh release view "$RELEASE_TAG" --json isDraft,isPrerelease,body,assets > "$state"
  python - "$state" "$SOURCE_SHA" <<'PY'
import json
from pathlib import Path
import sys

release = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
expected = f"ZephyrForge-Source-Commit: {sys.argv[2]}"
if release["isPrerelease"]:
    raise SystemExit("Error: refusing to modify a prerelease.")
if expected not in release["body"].splitlines():
    raise SystemExit("Error: existing release is not bound to this source commit.")
local = {path.name for path in Path("build/packages").iterdir()
         if path.is_file() and path.name != "release-state.json"}
unexpected = {asset["name"] for asset in release["assets"]} - local
if unexpected:
    raise SystemExit(f"Error: existing release contains unexpected assets: {', '.join(sorted(unexpected))}")
PY
else
  body="$RELEASE_BODY"$'\n\n'"ZephyrForge-Source-Commit: $SOURCE_SHA"
  gh release create "$RELEASE_TAG" --draft --verify-tag \
    --title "ZephyrForge $RELEASE_TAG" --notes "$body"
  gh release view "$RELEASE_TAG" --json isDraft,isPrerelease,body,assets > "$state"
fi

draft="$(python -c 'import json,sys; print(str(json.load(open(sys.argv[1]))["isDraft"]).lower())' "$state")"
while IFS= read -r -d '' file; do
  name="$(basename "$file")"
  if python - "$state" "$name" <<'PY'
import json
from pathlib import Path
import sys

release = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
raise SystemExit(0 if any(asset["name"] == sys.argv[2] for asset in release["assets"]) else 1)
PY
  then
    gh release download "$RELEASE_TAG" --pattern "$name" --dir "$verify_dir"
    expected="$(sha256sum "$file" | awk '{print $1}')"
    actual="$(sha256sum "$verify_dir/$name" | awk '{print $1}')"
    if [[ "$actual" != "$expected" ]]; then
      printf 'Error: existing immutable release asset differs: %s\n' "$name" >&2
      exit 1
    fi
  else
    if [[ "$draft" != true ]]; then
      printf 'Error: published release is missing immutable asset: %s\n' "$name" >&2
      exit 1
    fi
    gh release upload "$RELEASE_TAG" "$file"
  fi
done < <(find "$packages" -maxdepth 1 -type f ! -name release-state.json -print0 | sort -z)

if [[ "$draft" == true ]]; then
  gh release edit "$RELEASE_TAG" --draft=false
fi
