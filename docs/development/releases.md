# Release procedure

[Documentation](../README.md) / Development / Releases

Use this guide to publish packages. For installation, see [Flashing](../guides/flashing.md).
Complete [one-time publisher setup](#before-the-first-release) for the channels you use, then follow the
stable-tag checklist below.

- [Publish a stable tag](#publish-a-stable-tag)
- [Inspect release assets](#release-assets)
- [Understand publication and retries](#direct-pages-pypi-and-retries)
- [Use packaging helpers locally](#package-and-publication-helpers)

## Publish a stable tag

1. On the intended source ref, run [Release build packages](../../.github/workflows/release.yml) manually with
   the proposed tag, for example `v0.1.0`. The preflight builds and tests packages and attaches artifacts.
   Creating the tag is a separate step.
2. Inspect the artifacts, component inventory and dependency license notices, and [hardware qualification limits](../validation/README.md).
   Review radio and regulatory requirements before distributing radio-enabled binaries. Confirm preflight and
   PR checks passed on the exact commit you plan to tag. For a production-qualified claim, confirm the approved
   deployment scope and independent qualification/distribution review in the run record before tagging.
3. Check out that commit, then create and push the tag. Use `vMAJOR.MINOR.PATCH` with components from 0 to 255
   and no leading zeros, as enforced by the [version helper](../../tools/release/release-version.sh).
   Treat release tags as immutable. The workflow checks the tag commit against the triggering commit and binds the
   release to that source SHA; a retagged or mismatched release is refused.

   ```sh
   git tag v0.1.0
   git push origin v0.1.0
   ```

4. Check the published [release assets](#release-assets) and `SHA256SUMS.txt`. Verify that the release links to
   flashing, wiring, and qualification documentation at its source tag. Check
   [Direct Pages and PyPI](#direct-pages-pypi-and-retries) if those channels are configured.

Release and preflight builds use the validated version for firmware (`ZEPHYRFORGE_VERSION`), the .NET packages,
Direct, and the Python wheel. Package smoke checks verify the resulting identity before publication.
For source-checkout version derivation, see [host development](host-tools.md).
For release-input limitations and image comparison, see [reproducible firmware builds](reproducible-builds.md).

## Direct Pages, PyPI and retries

After a successful tag-triggered release, Pages downloads the **published release asset**, not
an untrusted PR artifact or a fresh build from `main`. It verifies the tag's source commit and
the Direct checksum and archive version/source metadata. The archive's `web/` directory,
with the project license, is served as the site root.

After the same release, **Publish Python to PyPI** downloads the released wheel, checks it against
`SHA256SUMS.txt` and the tag's source commit, and uploads that exact file. PyPI versions are immutable:
rerun only failed jobs after fixing external configuration, and publish corrections under a new version.

A manual **Publish Direct Pages** or **Publish Python to PyPI** run can republish an existing,
non-draft, non-prerelease tag after checking that the published release source matches the tag.
A manual **Publish .NET Packages** run rebuilds an existing tag and attaches run artifacts;
it does not modify an existing GitHub release. A Pages or PyPI setup/deployment failure does not undo
the separately completed GitHub release.

GitHub release publication creates a draft, uploads missing assets, and publishes only after all assets are present.
Retries resume a matching draft or verify an already published release without changing it. Missing published assets
are refused. Existing assets must match
the newly generated checksum exactly; the workflow never replaces a differing published asset. Fix a mismatch by
publishing a new version, not by retagging or rewriting the old release. PyPI also rejects replacing a published
version. Pages deploys the verified Direct archive from that same source-bound release.
Unexpected existing assets also block publication rather than leaking stale packages into a completed release.

### Component distribution decisions

Firmware packages include a resolved-component inventory with revisions, source and notice hashes, selected components,
blob identities and SDK runtime notices. Unknown component revisions, missing required notices and unresolved
distribution decisions block release packaging. The inventory is a conservative component set, not file-level license
certification; the release owner must reconcile the linked image and any additional obligations before distribution.

Wireless Pico binary artifacts are currently withheld because the declared blob license and accompanying resource
license require a distribution decision, including applicable SDK dependency material. Software CI still builds those
targets but does not publish their images. Full release preflight refuses wireless Pico packaging until the maintainer
confirms the applicable vendor terms and updates the version-controlled decision with evidence. Do not bypass this gate
or interpret an available download as redistribution approval.

The single-maintainer development foundation permits maintainer self-review plus mandatory CI. A production-qualified
deployment also requires an independent release review of its qualification and distribution evidence.
Never label self-review as independent approval or a software artifact as hardware qualification.

## Before the first release

1. Enable GitHub Actions and allow the project's pinned actions in the repository or organization policy.
2. For Direct, set **Settings > Pages > Build and deployment > Source** to **GitHub Actions** and review
   protection rules for the `github-pages` environment.
3. For Python, configure a PyPI Trusted Publisher or pending publisher for project `zephyrforge`, owner
   `djwinter29-oss`, repository `ZephyrForge`, workflow `publish-pypi.yml`, and environment `pypi`.
   Confirm project-name availability for new publishers.
4. Create the GitHub `pypi` environment, restrict it to the default branch, and configure any required
   reviewer approval. Trusted Publishing uses OIDC.

## Release assets

| Asset | Contents/use |
| --- | --- |
| Firmware ZIPs | [Filename patterns and board/storage identifiers](../guides/flashing.md#flash-a-release-image) |
| `zephyrforge-direct-vVERSION.zip` | Independent Direct `web/` app, `server.py`, project license and `RELEASE.txt` source metadata; run `python3 server.py` |
| `zephyrforge-VERSION-py3-none-any.whl` | Python host package with the `zephyrforge` command, bundled `host/web/src` bridge dashboard and license; also published to PyPI |
| `zephyrforge-host-vVERSION-linux-x64.tar.gz` | Self-contained Linux .NET host, dashboard assets and dependency notices |
| `zephyrforge-host-vVERSION-win-x64.zip` | Self-contained Windows .NET host |
| `zephyrforge-host-vVERSION-osx-arm64.tar.gz` | Self-contained Apple Silicon .NET host |
| `SHA256SUMS.txt` | SHA-256 of every package |

Firmware packages contain the flashable image, `zephyr.elf` from the same build, `BUILD-INFO.txt`, `LICENSE` and
`licenses/`, plus `build-inputs/` with the frozen west manifest, generated `.config`, `zephyr.dts`,
Python package/version inventory, dependency-content inventory, Python requirements, component distribution
inventory and machine-readable build receipt. The receipt records tool versions, configuration and dependency digests,
the patch-set digest and image hashes. The ELF carries symbols and
load addresses: use it with a debug probe, `picotool`, GDB or to decode
crash addresses. ESP32 boards are flashed from `zephyr.bin`, not the ELF.
Packages omit `FLASHING.txt`, the documentation tree and runner YAML files.
`BUILD-INFO.txt` identifies the build-time firmware version, source commit and dirty state, target board, storage
variant, build inputs and the SHA-256 of the image and ELF. Approved W firmware packages must include Infineon HAL and blob license notices.
`BUILD-INFO.txt` also records SHA-256 hashes of the embedded CYW43439 Wi-Fi firmware and CLM blob.
These images provide Wi-Fi only; a release build does not qualify the radio hardware.
License files are collected from available upstream license/notice files and the existing FatFs header; this
collection is not a completeness certification. Review upstream license terms before redistribution.

For host installation, see [Python](../guides/dashboards/python.md#install),
[.NET](../guides/dashboards/dotnet.md#run-the-host), and
[Direct](../guides/dashboards/direct.md#choose-how-to-run-it). Windows and macOS packages ship without publisher
signatures or notarization. Local OS security policy may require explicit approval.

## GitHub workflows

PR checks validate the source; release jobs package it; publication jobs deploy the verified release assets.

| Workflow | Trigger | Responsibility |
| --- | --- | --- |
| [PR Check](../../.github/workflows/pr-check.yml) | Pull requests, pushes to `main`, manual | Calls shared tests and the firmware target builds |
| [Host and firmware tests](../../.github/workflows/host-validation.yml) | Reusable, manual | Python 3.10/3.12 on Linux/macOS/Windows; Node 22 and .NET 10 on each OS; firmware unit/runtime and feature compile tests; documentation links |
| [Firmware build](../../.github/workflows/firmware-build.yml) | Reusable, manual | Immutable Zephyr/SDK build of every board and storage image, generated configuration checks, flashable images, build identity and available license notices |
| [Release build packages](../../.github/workflows/release.yml) | Stable version tags, manual preflight | Gates packages on shared validation and safely creates/resumes source-bound, checksummed GitHub release assets |
| [Publish .NET Packages](../../.github/workflows/publish-dotnet.yml) | Reusable, manual existing tag | Self-contained `linux-x64`, `win-x64`, `osx-arm64` archives; extracted-host smoke tests without hardware |
| [Publish Direct Pages](../../.github/workflows/publish-direct.yml) | Successful tagged release, manual published tag | Verifies the released Direct ZIP/checksum and source tag before deploying to Pages |
| [Publish Python to PyPI](../../.github/workflows/publish-pypi.yml) | Successful tagged release, manual published tag | Verifies the released wheel's checksum and source tag, then publishes it with Trusted Publishing |

Actions are pinned to commit SHAs. CI has read-only repository access; only the release job
can publish release assets, and only Pages and PyPI deployment get OIDC write permissions.
SDK release discovery uses the workflow's read-only GitHub token to avoid anonymous API rate limits.
PR checks cancel superseded runs; release/publication runs are not canceled mid-flight.
No workflow flashes hardware or tests an SD card.

### Repository merge and tag safeguards

The active `main` branch rules require pull requests, resolved review threads, and the strict
**Product validation** status check from GitHub Actions. That aggregate succeeds only when shared tests and all
firmware target builds succeed. Force pushes and deletion are prohibited; there are no bypass actors. Review approval
count remains zero.

An active tag ruleset forbids updating or deleting `v*` tags, without blocking their initial creation. These are
repository settings, not automatically installed by checking out the workflows; preserve them when configuring a fork.

## Package and publication helpers

Workflows call the scripts in [tools/release](../../tools/release) for packaging and release downloads, and the
installed-wheel check in [host/python/tests](../../host/python/tests). Run them from the repository root with the
same prerequisites and environment as the corresponding workflow; firmware collection instead runs from the Zephyr
workspace root with the checkout named `zephyrforge`. The workflows retain triggers, permissions, tool installation,
build commands, artifact transfer and publication actions.

| Script | Required environment and inputs |
| --- | --- |
| [build-wheel.sh](../../tools/release/build-wheel.sh) | `SETUPTOOLS_SCM_PRETEND_VERSION`; Python/pip. Stages assets and builds into `dist/`. |
| [check-wheel.sh](../../host/python/tests/check-wheel.sh) | `VERSION`; wheel in `dist/`. Installs into `build/wheel-check` and runs the installed-wheel check. |
| [package-direct.py](../../tools/release/package-direct.py) | `VERSION`, `SOURCE_SHA`; Git checkout. Builds and checks the extracted Direct ZIP. |
| [package-dotnet.py](../../tools/release/package-dotnet.py) | `VERSION`, `RID`; self-contained publish in `build/host-release` and restored packages in `build/nuget`. |
| [package-firmware.sh](../../tools/release/package-firmware.sh) | `STORAGE`, `FIRMWARE_BUILD`; completed build and its identity snapshot. `BOARD` selects `esp32s3` (default), `pico`, `pico_w`, `pico2` or `pico2_w`. |
| [archive.sh](../../tools/release/archive.sh) | `VERSION`; downloaded firmware artifacts in `build/firmware-packages` and host packages in `build/packages`; firmware ZIP metadata is normalized. |
| [publish-release.sh](../../tools/release/publish-release.sh) | `RELEASE_TAG`, `RELEASE_VERSION`, `SOURCE_SHA`, `RELEASE_BODY`, `GH_TOKEN`; resumes only matching releases and never replaces an existing asset. |
| [download-direct.sh](../../tools/release/download-direct.sh) | `RELEASE_TAG`, `SOURCE_SHA`, `GH_TOKEN`, `GH_REPO`; fetches and verifies the released site for Pages. |
| [download-wheel.sh](../../tools/release/download-wheel.sh) | `RELEASE_TAG`, `SOURCE_SHA`, `GH_TOKEN`; fetches and verifies the released wheel for PyPI. |

Invoke Python scripts with `python` and shell scripts with `bash`. Use fresh staging/output directories, as in CI.
`SOURCE_SHA` may be empty for manual publication downloads; tag and checksum checks still apply.
The download helpers do not publish anything themselves. Package smoke checks start only local loopback hosts.

### Reproduce the Python release wheel

Use a fresh checkout of the release commit and an active Python 3.12 venv. The build helper stages the license
and shared dashboard in the package source, then writes the wheel to `dist/`. The check helper installs it
into `build/wheel-check` and tests the installed package with the expected version.

```sh
VERSION=$(bash tools/release/release-version.sh v0.1.0)
SETUPTOOLS_SCM_PRETEND_VERSION="$VERSION" bash tools/release/build-wheel.sh
VERSION="$VERSION" bash host/python/tests/check-wheel.sh
```
