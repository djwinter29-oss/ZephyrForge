"""Firmware package contents and release archives, without hardware or downloads."""

import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tarfile
import unittest
from unittest.mock import patch
import zipfile


ROOT = Path(__file__).resolve().parents[2]


class FirmwarePackageTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.workspace = Path(temporary.name)
        self.repo = self.workspace / "zephyrforge"
        self.build = self.workspace / "firmware-build"
        self.write("zephyrforge/LICENSE", "project license")
        self.write("zephyrforge/docs/README.md", "package documentation")
        self.write("bin/git", '#!/bin/sh\ncase "$*" in *rev-parse*) echo aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa;; esac\n')
        (self.workspace / "bin/git").chmod(0o755)
        for component in ("zephyr", "modules/hal/rpi_pico", "modules/hal/cmsis_6",
                          "modules/hal/espressif", "modules/hal/stm32", "modules/crypto/mbedtls"):
            self.write(f"{component}/LICENSE", f"{component} license")
        self.write("modules/fs/fatfs/ff.c", "/* FatFs license */\n")
        for name in ("zephyr.bin", "zephyr.uf2", "zephyr.elf", "zephyr.dts", "runners.yaml"):
            self.write(f"firmware-build/zephyr/{name}", "fixture")
        self.write("firmware-build/zephyr/.config", "CONFIG_TEST=y\n")
        self.write("firmware-build/west-manifest.yml", "manifest: fixture\n")
        self.write("firmware-build/python-tooling.lock", "west==1.5.0\n")
        self.write("zephyrforge/tools/firmware/requirements.lock", "west==1.5.0\n")
        self.write("modules/hal/infineon/zephyr/LICENSE.txt", "radio source license")
        self.write("sdk/fixture/share/licenses/gcc/COPYING.RUNTIME", "runtime exception")
        policy = json.loads((ROOT / "tools/release/components.json").read_text())
        paths = {"zephyr": "zephyr", "cmsis_6": "modules/hal/cmsis_6", "fatfs": "modules/fs/fatfs",
                 "hal_espressif": "modules/hal/espressif", "hal_infineon": "modules/hal/infineon",
                 "hal_rpi_pico": "modules/hal/rpi_pico", "hal_stm32": "modules/hal/stm32",
                 "mbedtls": "modules/crypto/mbedtls"}
        self.write("firmware-build/dependency-inputs.json", json.dumps({
            "conformant": True, "sdk": {"archives_verified": True}, "dependencies": [
                {"name": name, "path": paths[name], "revision": value["revision"], "blobs": []}
                for name, value in policy.items()]}))

    def write(self, path, content):
        target = self.workspace / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content)

    def run_package(self, board, target, storage="sdmmc", config_storage=None, identity_storage=None,
                    package_version=None, c6_simple_boot=True, c6_flash_size=8388608,
                    c6_app_address="0x0", replace_image_after_snapshot=False, identity_version="0.1.0",
                    clear_package=True, replace_elf_after_snapshot=False, source_dirty=False,
                    release_tag=False, replace_manifest_after_snapshot=False, release_inputs_verified=True,
                    replace_dependencies_after_snapshot=False, wifi=False, stm32_usb=True,
                    stm32_flash_size=None, stm32_load_offset="0x0"):
        package = self.repo / "build/firmware-package"
        if clear_package and package.exists():
            shutil.rmtree(package)
        config = f'CONFIG_BOARD_TARGET="{target}"\n'
        config_storage = storage if config_storage is None else config_storage
        if config_storage != "none":
            config += "\n".join(f"CONFIG_{symbol}=y" for symbol in (
                "DISK_ACCESS", "DISK_DRIVER_SDMMC", "FILE_SYSTEM",
                "FAT_FILESYSTEM_ELM", "FS_FATFS_EXFAT"))
            config += "\n"
            if not (board in ("blackpill_f411ce", "nucleo_h753zi") and config_storage == "sdmmc"):
                config += "CONFIG_SDHC=y\n"
            if board != "esp32c6":
                config += "CONFIG_USBD_MSC_CLASS=y\n"
            driver = {
                "esp32s3": "SDHC_ESP32",
                "esp32c6": "SPI_SDHC",
                "pico": "ZF_SDHC_RPI_PICO_PIO",
                "pico_w": "ZF_SDHC_RPI_PICO_PIO",
                "pico2": "ZF_SDHC_RPI_PICO_PIO",
                "pico2_w": "ZF_SDHC_RPI_PICO_PIO",
                "blackpill_f411ce": "SDMMC_STM32",
                "nucleo_h753zi": "SDMMC_STM32",
            }[board] if config_storage == "sdmmc" else "SPI_SDHC"
            config += f"CONFIG_{driver}=y\n"
        if board == "esp32s3":
            config += "CONFIG_ESP_SIMPLE_BOOT=y\nCONFIG_FLASH_SIZE=16777216\n"
            self.write("firmware-build/zephyr/runners.yaml",
                       "  - --esp-app-address=0x0\n"
                       "  - --esp-flash-mode=dio\n"
                       "  - --esp-flash-freq=80m\n"
                       "  - --esp-flash-size=16MB\n")
        elif board == "esp32c6":
            config += ("CONFIG_ESP_SIMPLE_BOOT=y\n" if c6_simple_boot else
                       "# CONFIG_ESP_SIMPLE_BOOT is not set\n")
            config += f"CONFIG_FLASH_SIZE={c6_flash_size}\n"
            self.write("firmware-build/zephyr/runners.yaml",
                       f"  - --esp-app-address={c6_app_address}\n"
                       "  - --esp-flash-mode=dio\n"
                       "  - --esp-flash-freq=80m\n"
                       "  - --esp-flash-size=8MB\n")
        elif board in ("blackpill_f411ce", "nucleo_h753zi"):
            flash_size = 512 if board == "blackpill_f411ce" else 2048
            code_size = "0x60000" if board == "blackpill_f411ce" else "0x1e0000"
            config += f"CONFIG_FLASH_SIZE={flash_size if stm32_flash_size is None else stm32_flash_size}\n"
            config += f"CONFIG_USE_DT_CODE_PARTITION=y\nCONFIG_FLASH_LOAD_OFFSET={stm32_load_offset}\n"
            config += f"CONFIG_FLASH_LOAD_SIZE={code_size}\n"
            if stm32_usb:
                config += "CONFIG_ZF_USB_HID=y\n"
        self.write("firmware-build/zephyr/.config", config)
        if wifi:
            self.write("firmware-build/zephyr/.config", config + "CONFIG_ZF_WIFI=y\n")
        identity_storage = storage if identity_storage is None else identity_storage
        image_name = "zephyr.uf2" if board.startswith("pico") else "zephyr.bin"
        image_hash = hashlib.sha256((self.build / "zephyr" / image_name).read_bytes()).hexdigest()
        elf_hash = hashlib.sha256((self.build / "zephyr/zephyr.elf").read_bytes()).hexdigest()
        identity = (
            f"FIRMWARE_VERSION={identity_version}\n"
            "SOURCE_COMMIT=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
            f"SOURCE_DIRTY={str(source_dirty).lower()}\n"
            f"BOARD={board}\nTARGET={target}\nSTORAGE={identity_storage}\n"
            f"IMAGE_SHA256={image_hash}\nELF_SHA256={elf_hash}\n"
            f"WEST_MANIFEST_SHA256={hashlib.sha256((self.build / 'west-manifest.yml').read_bytes()).hexdigest()}\n"
            f"CONFIG_SHA256={hashlib.sha256((self.build / 'zephyr/.config').read_bytes()).hexdigest()}\n"
            f"DEVICETREE_SHA256={hashlib.sha256((self.build / 'zephyr/zephyr.dts').read_bytes()).hexdigest()}\n"
            f"PYTHON_TOOLING_LOCK_SHA256={hashlib.sha256((self.build / 'python-tooling.lock').read_bytes()).hexdigest()}\n"
            "PATCH_SET_SHA256=" + "b" * 64 + "\n"
            f"DEPENDENCY_INPUTS_SHA256={hashlib.sha256((self.build / 'dependency-inputs.json').read_bytes()).hexdigest()}\n"
            f"REQUIREMENTS_LOCK_SHA256={hashlib.sha256((self.repo / 'tools/firmware/requirements.lock').read_bytes()).hexdigest()}\n"
            f"RELEASE_INPUTS_VERIFIED={str(release_inputs_verified).lower()}\n"
            f"COMPILER={self.workspace / 'sdk/fixture/bin/fixture-gcc'}\n"
            "COMPILER_VERSION=fixture gcc 1.0\nWEST_VERSION=West version: v1.5.0\nSDK_VERSION=0.17.4\n"
        )
        if board in ("pico_w", "pico2_w"):
            resources = "modules/hal/infineon/zephyr/blobs/img/whd/resources"
            for name in ("firmware/COMPONENT_43439/43439A0.bin",
                         "clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0.clm_blob"):
                path = self.workspace / resources / name
                digest = hashlib.sha256(path.read_bytes()).hexdigest()
                key = "RADIO_FIRMWARE_SHA256" if name.startswith("firmware/") else "RADIO_CLM_SHA256"
                identity += f"{key}={digest}\n"
        self.write("firmware-build/zephyrforge-build-info.txt", identity)
        if replace_image_after_snapshot:
            self.write(f"firmware-build/zephyr/{image_name}", "replaced")
        if replace_elf_after_snapshot:
            self.write("firmware-build/zephyr/zephyr.elf", "replaced")
        if replace_manifest_after_snapshot:
            self.write("firmware-build/west-manifest.yml", "changed\n")
        if replace_dependencies_after_snapshot:
            self.write("firmware-build/dependency-inputs.json", "{}\n")
        env = {**os.environ, "BOARD": board, "STORAGE": storage, "FIRMWARE_BUILD": str(self.build),
               "PATH": f"{self.workspace / 'bin'}:{os.environ['PATH']}"}
        env.pop("ZEPHYRFORGE_RELEASE_BUILD", None)
        if release_tag:
            env.update(GITHUB_REF_TYPE="tag", GITHUB_EVENT_NAME="push")
        if package_version is not None:
            env["ZEPHYRFORGE_VERSION"] = package_version
        result = subprocess.run(["bash", str(ROOT / "tools/release/package-firmware.sh")],
                                cwd=self.workspace, env=env, capture_output=True, text=True, check=False)
        return result, package

    def package(self, board, target, storage="sdmmc"):
        result, package = self.run_package(board, target, storage)
        self.assertEqual(result.returncode, 0, result.stderr)
        return package

    def test_minimal_contents_for_each_board_and_storage(self):
        self.write("modules/hal/infineon/LICENSE", "radio license")
        resources = "modules/hal/infineon/zephyr/blobs/img/whd/resources"
        self.write(f"{resources}/firmware/COMPONENT_43439/43439A0.bin", "firmware")
        self.write(f"{resources}/clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0.clm_blob", "clm")
        boards = {
            "esp32s3": "esp32s3_devkitc/esp32s3/procpu",
            "esp32c6": "esp32c6_devkitc/esp32c6/hpcore",
            "pico": "rpi_pico/rp2040",
            "pico_w": "rpi_pico/rp2040/w",
            "pico2": "rpi_pico2/rp2350a/m33",
            "pico2_w": "rpi_pico2/rp2350a/m33/w",
            "blackpill_f411ce": "blackpill_f411ce/stm32f411xe",
            "nucleo_h753zi": "nucleo_h753zi/stm32h753xx",
        }
        for board, target in boards.items():
            storage_profiles = ("sd-spi", "none") if board == "esp32c6" else ("sdmmc", "sd-spi", "none")
            for storage in storage_profiles:
                with self.subTest(board=board, storage=storage):
                    package = self.package(board, target, storage)
                    image = "zephyr.uf2" if board.startswith("pico") else "zephyr.bin"
                    self.assertEqual({path.name for path in package.iterdir()},
                                     {image, "zephyr.elf", "BUILD-INFO.txt", "LICENSE", "licenses", "build-inputs"})
                    self.assertEqual((package / image).read_text(), "fixture")
                    self.assertEqual((package / "zephyr.elf").read_text(), "fixture")
                    inputs = package / "build-inputs"
                    self.assertEqual({path.name for path in inputs.iterdir()}, {
                        "west-manifest.yml", "python-tooling.lock", "zephyr.config", "zephyr.dts",
                        "BUILD-RECEIPT.txt", "dependency-inputs.json", "requirements.lock",
                        "component-inventory.json"})
                    self.assertEqual((inputs / "west-manifest.yml").read_text(), "manifest: fixture\n")
                    self.assertIn("PATCH_SET_SHA256=" + "b" * 64, (inputs / "BUILD-RECEIPT.txt").read_text())
                    info = (package / "BUILD-INFO.txt").read_text()
                    for value in (target, storage, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "0.1.0"):
                        self.assertIn(value, info)

    def test_stm32_package_rejects_wrong_flash_layout_missing_hid_and_wireless(self):
        cases = (
            ({"stm32_flash_size": 1024}, "CONFIG_FLASH_SIZE=512"),
            ({"stm32_load_offset": "0x20000"}, "CONFIG_FLASH_LOAD_OFFSET=0x0"),
            ({"stm32_usb": False}, "CONFIG_ZF_USB_HID"),
            ({"wifi": True}, "must not include CONFIG_ZF_WIFI"),
        )
        for options, error in cases:
            with self.subTest(options=options):
                result, package = self.run_package(
                    "blackpill_f411ce", "blackpill_f411ce/stm32f411xe", storage="none", **options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(error, result.stderr)
                self.assertFalse(package.exists())

    def test_package_uses_built_identity_instead_of_packaging_environment(self):
        image = b"built firmware image"
        self.write("firmware-build/zephyr/zephyr.uf2", image.decode())
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", package_version="9.8.7")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((package / "zephyr.uf2").read_bytes(), image)
        info = (package / "BUILD-INFO.txt").read_text()
        self.assertIn("Firmware version: 0.1.0", info)
        self.assertNotIn("9.8.7", info)
        self.assertIn("Source commit: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", info)

    def test_package_rejects_storage_profile_mismatch(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", config_storage="sdmmc")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("pico2 none packaging must not include CONFIG_", result.stderr)
        self.assertFalse(package.exists())

    def test_package_rejects_build_identity_profile_mismatch(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none",
            config_storage="none", identity_storage="sdmmc")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("build identity does not match BOARD=pico2 STORAGE=none", result.stderr)
        self.assertFalse(package.exists())

    def test_package_rejects_firmware_version_outside_identity_field_range(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", identity_version="0.1.256")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unsupported firmware version in build identity snapshot", result.stderr)
        self.assertFalse(package.exists())

    def test_package_rejects_image_replaced_after_build_snapshot(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", replace_image_after_snapshot=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("firmware image does not match build identity snapshot", result.stderr)
        self.assertFalse(package.exists())

    def test_package_rejects_elf_replaced_after_build_snapshot(self):
        result, package = self.run_package(
            "esp32s3", "esp32s3_devkitc/esp32s3/procpu", storage="none", replace_elf_after_snapshot=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("firmware ELF does not match build identity snapshot", result.stderr)
        self.assertFalse(package.exists())

    def test_package_rejects_build_inputs_changed_after_snapshot(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", replace_manifest_after_snapshot=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("build input does not match build identity snapshot", result.stderr)
        self.assertFalse(package.exists())

    def test_dirty_development_package_is_allowed_but_tagged_release_is_rejected(self):
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", source_dirty=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Source tree dirty: true", (package / "BUILD-INFO.txt").read_text())
        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", source_dirty=True, release_tag=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("require clean matching source and verified release inputs", result.stderr)

    def test_release_rejects_unverified_inputs_and_changed_dependency_receipt(self):
        result, _ = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", release_inputs_verified=False, release_tag=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("verified release inputs", result.stderr)
        result, _ = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", replace_dependencies_after_snapshot=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("build input does not match", result.stderr)

    def test_wireless_pico_distribution_requires_vendor_review(self):
        resources = "modules/hal/infineon/zephyr/blobs/img/whd/resources"
        self.write(f"{resources}/firmware/COMPONENT_43439/43439A0.bin", "firmware")
        self.write(f"{resources}/clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0.clm_blob", "clm")
        result, package = self.run_package("pico_w", "rpi_pico/rp2040/w", storage="none", wifi=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("vendor binary distribution terms", result.stderr)
        self.assertFalse(package.exists())

    def test_repackaging_replaces_previous_target_image(self):
        result, package = self.run_package("esp32s3", "esp32s3_devkitc/esp32s3/procpu", storage="none")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((package / "zephyr.bin").is_file())

        result, package = self.run_package(
            "pico2", "rpi_pico2/rp2350a/m33", storage="none", clear_package=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual({path.name for path in package.iterdir()},
                         {"zephyr.uf2", "zephyr.elf", "BUILD-INFO.txt", "LICENSE", "licenses", "build-inputs"})

    def test_c6_package_rejects_incompatible_flash_layout(self):
        target = "esp32c6_devkitc/esp32c6/hpcore"
        cases = (
            ({"c6_simple_boot": False}, "CONFIG_ESP_SIMPLE_BOOT=y"),
            ({"c6_flash_size": 4194304}, "CONFIG_FLASH_SIZE=8388608"),
            ({"c6_app_address": "0x10000"}, "--esp-app-address=0x0"),
        )
        for options, expected in cases:
            with self.subTest(options=options):
                result, package = self.run_package("esp32c6", target, storage="none", **options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(expected, result.stderr)
                self.assertFalse(package.exists())

    def test_w_package_includes_infineon_blob_license_and_embedded_blob_hashes(self):
        self.write("modules/hal/infineon/LICENSE", "Infineon HAL license")
        self.write("modules/hal/infineon/zephyr/blobs/license.txt", "radio firmware license")
        blobs = ("firmware/COMPONENT_43439/43439A0.bin",
                 "clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0.clm_blob")
        for blob in blobs:
            self.write(f"modules/hal/infineon/zephyr/blobs/img/whd/resources/{blob}", blob)
        package = self.package("pico2_w", "rpi_pico2/rp2350a/m33/w")
        self.assertEqual((package / "licenses/modules/hal/infineon/zephyr/blobs/license.txt").read_text(),
                         "radio firmware license")
        info = (package / "BUILD-INFO.txt").read_text()
        self.assertIn("Wi-Fi only; Bluetooth transport is unsupported", info)
        for blob in blobs:
            self.assertIn(hashlib.sha256(blob.encode()).hexdigest(), info)

    def test_non_w_package_does_not_require_radio_dependencies(self):
        package = self.package("pico", "rpi_pico/rp2040")
        self.assertTrue((package / "zephyr.uf2").is_file())
        self.assertFalse((package / "licenses/modules/hal/infineon").exists())
        self.assertNotIn("CYW43439", (package / "BUILD-INFO.txt").read_text())


class ReleaseArchiveTests(unittest.TestCase):
    def test_all_firmware_variants_are_archived_unchanged_and_checksummed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            packages = root / "build/packages"
            packages.mkdir(parents=True)
            expected = {}
            for board in ("esp32s3", "esp32c6", "pico", "pico_w", "pico2", "pico2_w",
                          "blackpill_f411ce", "nucleo_h753zi"):
                for storage in (("sd-spi", "none") if board == "esp32c6" else ("sdmmc", "sd-spi", "none")):
                    artifact = root / f"build/firmware-packages/zephyrforge-{board}-{storage}-software-build"
                    image = "zephyr.uf2" if board.startswith("pico") else "zephyr.bin"
                    contents = {
                        image: f"{board}-{storage}".encode(),
                        "zephyr.elf": f"{board}-{storage}-elf".encode(),
                        "BUILD-INFO.txt": b"build identity",
                        "LICENSE": b"project license",
                        "licenses/dependency/LICENSE": b"dependency license",
                    }
                    for name, content in contents.items():
                        path = artifact / name
                        path.parent.mkdir(parents=True, exist_ok=True)
                        path.write_bytes(content)
                    target = f"{board}-devkitc" if board.startswith("esp32") else board
                    expected[f"zephyrforge-firmware-v1.2.3-{target}-{storage}.zip"] = contents
            for name in ("zephyrforge-direct-v1.2.3.zip", "zephyrforge-host-v1.2.3-win-x64.zip",
                         "zephyrforge-host-v1.2.3-linux-x64.tar.gz", "zephyrforge-1.2.3-py3-none-any.whl"):
                (packages / name).write_bytes(b"host package fixture")
            result = subprocess.run(["bash", str(ROOT / "tools/release/archive.sh")],
                                    cwd=root, env={**os.environ, "VERSION": "1.2.3"},
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            first_hashes = {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                            for path in packages.glob("*.zip")}
            actual = {path.name for path in packages.glob("zephyrforge-firmware-*.zip")}
            self.assertEqual(actual, set(expected))
            for name, contents in expected.items():
                with zipfile.ZipFile(packages / name) as archive:
                    files = {item.filename: archive.read(item) for item in archive.infolist() if not item.is_dir()}
                    self.assertEqual(files, contents)
            checksums = {}
            for line in (packages / "SHA256SUMS.txt").read_text().splitlines():
                digest, name = line.split(maxsplit=1)
                checksums[name] = digest
            self.assertEqual(set(checksums), {path.name for path in packages.iterdir()} - {"SHA256SUMS.txt"})
            for name, digest in checksums.items():
                self.assertEqual(digest, hashlib.sha256((packages / name).read_bytes()).hexdigest())
            sample = packages / "zephyrforge-firmware-v1.2.3-pico-none.zip"
            with zipfile.ZipFile(sample) as archive:
                self.assertEqual([item.filename for item in archive.infolist()],
                                 sorted(item.filename for item in archive.infolist()))
                self.assertTrue(all(item.date_time == (1980, 1, 1, 0, 0, 0) for item in archive.infolist()))
            for path in root.glob("build/firmware-packages/**/*"):
                if path.is_file():
                    os.utime(path, (1_700_000_000, 1_700_000_000))
            result = subprocess.run(["bash", str(ROOT / "tools/release/archive.sh")],
                                    cwd=root, env={**os.environ, "VERSION": "1.2.3"},
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(first_hashes, {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                                           for path in packages.glob("*.zip")})


class ReleaseHelperTests(unittest.TestCase):
    def test_dotnet_package_normalizes_archive_before_host_smoke(self):
        spec = importlib.util.spec_from_file_location("package_dotnet", ROOT / "tools/release/package-dotnet.py")
        helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(helper)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for relative, contents in (
                ("LICENSE", "project notice"),
                ("host/web/src/index.html", "dashboard"),
                ("build/host-release/ZephyrForge.deps.json", '{"libraries":{"ZephyrForge/1.2.3":{}}}'),
                ("build/nuget/fixture/LICENSE", "dependency notice"),
            ):
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(contents)
            (root / "tools/release").mkdir(parents=True)
            shutil.copyfile(ROOT / "tools/release/normalize-archive.py", root / "tools/release/normalize-archive.py")
            previous = Path.cwd()
            try:
                os.chdir(root)
                with patch.dict(os.environ, VERSION="1.2.3", RID="linux-x64"), \
                        patch.object(helper.subprocess, "check_output", return_value="a" * 40), \
                        patch.object(helper.shutil, "unpack_archive", side_effect=RuntimeError("host smoke boundary")):
                    with self.assertRaisesRegex(RuntimeError, "host smoke boundary"):
                        helper.main()
            finally:
                os.chdir(previous)
            with tarfile.open(root / "build/packages/zephyrforge-host-v1.2.3-linux-x64.tar.gz", "r:gz") as archive:
                self.assertTrue(all(member.mtime == 315532800 for member in archive))

    def test_tarball_normalization_removes_source_order_and_timestamp_variance(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            helper = ROOT / "tools/release/normalize-archive.py"
            outputs = []
            for attempt, entries in enumerate((
                (("z.txt", b"z"), ("a.txt", b"a")),
                (("a.txt", b"a"), ("z.txt", b"z")),
            )):
                archive_path = root / f"package-{attempt}.tar.gz"
                with tarfile.open(archive_path, "w:gz") as archive:
                    for name, contents in entries:
                        info = tarfile.TarInfo(name)
                        info.size = len(contents)
                        info.mtime = 1_600_000_000 + attempt
                        archive.addfile(info, io.BytesIO(contents))
                result = subprocess.run(
                    [sys.executable, str(helper), "tar.gz", str(archive_path)],
                    capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode, 0, result.stderr)
                outputs.append(hashlib.sha256(archive_path.read_bytes()).hexdigest())
                with tarfile.open(archive_path, "r:gz") as archive:
                    self.assertEqual([item.name for item in archive.getmembers()], ["a.txt", "z.txt"])
                    self.assertTrue(all(item.mtime == 315532800 for item in archive.getmembers()))
            self.assertEqual(outputs[0], outputs[1])

    def test_wheel_build_uses_fresh_isolated_asset_staging(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "tools/release").mkdir(parents=True)
            shutil.copy(ROOT / "tools/release/build-wheel.sh", root / "tools/release/build-wheel.sh")
            shutil.copy(ROOT / "tools/release/normalize-archive.py", root / "tools/release/normalize-archive.py")
            (root / "host/python/src/zephyrforge/web").mkdir(parents=True)
            (root / "host/web/src").mkdir(parents=True)
            (root / "host/python/src/zephyrforge/web/stale.txt").write_text("stale")
            (root / "host/web/src/current.txt").write_text("current")
            (root / "host/python/pyproject.toml").write_text("[build-system]\n")
            (root / "host/python/README.md").write_text("fixture")
            (root / "LICENSE").write_text("current license")
            (root / "host/python/LICENSE").write_text("old license")
            (root / "dist").mkdir()
            (root / "dist/old.whl").write_bytes(b"old")
            fake_bin = root / "fake-bin"
            fake_bin.mkdir()
            fake_python = fake_bin / "python"
            fake_python.write_text(
                "#!/usr/bin/env python3\n"
                "import os, pathlib, subprocess, sys, zipfile\n"
                "if sys.argv[1:3] == ['-m', 'pip']:\n"
                "    source = pathlib.Path(sys.argv[sys.argv.index('--no-deps') + 1])\n"
                "    web = source / 'src/zephyrforge/web'\n"
                "    assert (web / 'current.txt').read_text() == 'current'\n"
                "    assert not (web / 'stale.txt').exists()\n"
                "    assert (source / 'LICENSE').read_text() == 'current license'\n"
                "    wheel_dir = pathlib.Path(sys.argv[sys.argv.index('--wheel-dir') + 1])\n"
                "    with zipfile.ZipFile(wheel_dir / 'fixture.whl', 'w') as archive:\n"
                "        archive.writestr('wheel-entry', 'ok')\n"
                "else:\n"
                "    os.execv(sys.executable, [sys.executable, *sys.argv[1:]])\n")
            fake_python.chmod(0o755)
            result = subprocess.run(
                ["bash", str(root / "tools/release/build-wheel.sh")],
                cwd=root, env={**os.environ, "PATH": f"{fake_bin}:{os.environ['PATH']}"},
                capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual({path.name for path in (root / "dist").iterdir()}, {"fixture.whl"})
            self.assertEqual((root / "host/python/src/zephyrforge/web/stale.txt").read_text(), "stale")
            with zipfile.ZipFile(root / "dist/fixture.whl") as archive:
                self.assertEqual(archive.namelist(), ["wheel-entry"])
                self.assertEqual(archive.infolist()[0].date_time, (1980, 1, 1, 0, 0, 0))

    def test_release_publication_resumes_missing_assets_without_replacing_existing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            packages = root / "build/packages"
            packages.mkdir(parents=True)
            first = packages / "first.bin"
            first.write_bytes(b"first")
            second = packages / "second.bin"
            second.write_bytes(b"second")
            (packages / "SHA256SUMS.txt").write_text("checksums")
            state = root / "release.json"
            state.write_text(json.dumps({
                "tagName": "v1.2.3",
                "isDraft": True,
                "isPrerelease": False,
                "body": "Release notes\nZephyrForge-Source-Commit: " + "a" * 40,
                "assets": [{"name": "first.bin"}],
            }))
            remote = root / "remote"
            remote.mkdir()
            shutil.copyfile(first, remote / first.name)
            log = root / "gh.log"
            fake_bin = root / "fake-bin"
            fake_bin.mkdir()
            gh = fake_bin / "gh"
            gh.write_text(
                f"#!{sys.executable}\n"
                "import json, os, pathlib, shutil, sys\n"
                "state = pathlib.Path(os.environ['MOCK_GH_STATE'])\n"
                "remote = pathlib.Path(os.environ['MOCK_GH_REMOTE'])\n"
                "log = pathlib.Path(os.environ['MOCK_GH_LOG'])\n"
                "args = sys.argv[1:]\n"
                "with log.open('a') as output: output.write(' '.join(args) + '\\n')\n"
                "data = json.loads(state.read_text())\n"
                "if args[0] == 'release' and args[1] == 'list': print(data['tagName'])\n"
                "elif args[0] == 'release' and args[1] == 'view': print(json.dumps(data))\n"
                "elif args[0] == 'release' and args[1] == 'download':\n"
                "    name = args[args.index('--pattern') + 1]\n"
                "    dest = pathlib.Path(args[args.index('--dir') + 1]); dest.mkdir(parents=True, exist_ok=True)\n"
                "    shutil.copyfile(remote / name, dest / name)\n"
                "elif args[0] == 'release' and args[1] == 'upload':\n"
                "    source = pathlib.Path(args[-1]); name = source.name\n"
                "    if any(asset['name'] == name for asset in data['assets']): raise SystemExit(4)\n"
                "    shutil.copyfile(source, remote / name); data['assets'].append({'name': name})\n"
                "    state.write_text(json.dumps(data))\n"
                "elif args[0] == 'release' and args[1] == 'edit':\n"
                "    data['isDraft'] = False; state.write_text(json.dumps(data))\n"
                "else: raise SystemExit(f'unexpected mock gh command: {args}')\n")
            gh.chmod(0o755)
            env = {
                **os.environ,
                "PATH": f"{fake_bin}:{os.environ['PATH']}",
                "MOCK_GH_STATE": str(state),
                "MOCK_GH_REMOTE": str(remote),
                "MOCK_GH_LOG": str(log),
                "RELEASE_TAG": "v1.2.3",
                "RELEASE_VERSION": "1.2.3",
                "SOURCE_SHA": "a" * 40,
                "RELEASE_BODY": "Release notes",
            }
            helper = ROOT / "tools/release/publish-release.sh"
            for attempt in range(2):
                result = subprocess.run(["bash", str(helper)], cwd=root, env=env,
                                        capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode, 0, result.stderr)
            state_data = json.loads(state.read_text())
            self.assertFalse(state_data["isDraft"])
            self.assertEqual({asset["name"] for asset in state_data["assets"]},
                             {"first.bin", "second.bin", "SHA256SUMS.txt"})
            uploads_before = log.read_text().count("release upload")
            missing = packages / "new.bin"
            missing.write_bytes(b"new artifact")
            result = subprocess.run(["bash", str(helper)], cwd=root, env=env,
                                    capture_output=True, text=True, check=False)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("published release is missing immutable asset: new.bin", result.stderr)
            self.assertEqual(log.read_text().count("release upload"), uploads_before)
            missing.unlink()
            incomplete_state = json.loads(state.read_text())
            incomplete_state["isDraft"] = True
            incomplete_state["assets"].append({"name": "unexpected.bin"})
            state.write_text(json.dumps(incomplete_state))
            result = subprocess.run(["bash", str(helper)], cwd=root, env=env,
                                    capture_output=True, text=True, check=False)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("existing release contains unexpected assets: unexpected.bin", result.stderr)
            self.assertEqual(log.read_text().count("release upload"), uploads_before)
            state.write_text(json.dumps(state_data))
            first.write_bytes(b"replacement")
            result = subprocess.run(["bash", str(helper)], cwd=root, env=env,
                                    capture_output=True, text=True, check=False)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("existing immutable release asset differs: first.bin", result.stderr)
            self.assertEqual(log.read_text().count("release upload"), uploads_before)


if __name__ == "__main__":
    unittest.main()
