#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong
set -euo pipefail

version=$(bash tools/firmware/release-version.sh "$RELEASE_TAG")
test "$(gh release view "$RELEASE_TAG" --json isDraft,isPrerelease \
  --jq '.isDraft == false and .isPrerelease == false')" = true
git fetch --no-tags origin "refs/tags/$RELEASE_TAG"
tag_sha="$(git rev-parse 'FETCH_HEAD^{commit}')"
if [ -n "$SOURCE_SHA" ] && [ "$tag_sha" != "$SOURCE_SHA" ]; then
  printf 'Error: published tag does not match the release workflow source commit.\n' >&2
  exit 1
fi
release_source=$(gh release view "$RELEASE_TAG" --json body --jq '.body' |
  sed -n 's/^ZephyrForge-Source-Commit: //p')
if [ "$release_source" != "$tag_sha" ]; then
  printf 'Error: published release source does not match the tag commit.\n' >&2
  exit 1
fi
mkdir dist
gh release download "$RELEASE_TAG" --pattern "zephyrforge-$version-py3-none-any.whl" \
  --pattern SHA256SUMS.txt --dir dist
cd dist
sha256sum --check SHA256SUMS.txt --ignore-missing
rm SHA256SUMS.txt
