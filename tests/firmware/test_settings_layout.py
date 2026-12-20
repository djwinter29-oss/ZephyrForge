"""Verify that read-only flash aliases prevent a settings build."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "firmware/tests/ztest/native/runtime"


@unittest.skipUnless(os.environ.get("ZEPHYR_BASE"), "requires an initialized Zephyr environment")
class SettingsLayoutTest(unittest.TestCase):
    def test_read_only_overlaps_fail_the_build(self):
        overlays = {
            "settings partition": "&storage_partition { read-only; };",
            "mapped alias": "&boot_partition { reg = <0xfc800 0x400>; };",
            "fixed alias": "&test_read_only_overlap { reg = <0xfc800 0x400>; };",
            "fixed subpartition": """
                &flash0 {
                    test-fixed-partitions {
                        partition@fc000 {
                            compatible = "fixed-subpartitions";
                            reg = <0xfc000 0x1000>;
                            ranges = <0 0xfc000 0x1000>;
                            #address-cells = <1>;
                            #size-cells = <1>;
                            partition@800 { reg = <0x800 0x400>; read-only; };
                        };
                    };
                };
            """,
        }
        with tempfile.TemporaryDirectory(prefix="zf-settings-layout-") as directory:
            root = Path(directory)
            for name, overlay in overlays.items():
                with self.subTest(name=name):
                    test_dir = root / name.replace(" ", "-")
                    test_dir.mkdir()
                    extra = test_dir / "overlap.overlay"
                    extra.write_text(overlay, encoding="utf-8")
                    build = test_dir / "build"
                    configure = subprocess.run(
                        ["cmake", "-GNinja", "-S", str(APP), "-B", str(build),
                         "-DBOARD=native_sim/native/64", "-DZEPHYR_TOOLCHAIN_VARIANT=host",
                         f"-DPython3_EXECUTABLE={sys.executable}",
                         f"-DDTC_OVERLAY_FILE={APP / 'app.overlay'};{extra}"],
                        capture_output=True, text=True, check=False,
                    )
                    self.assertEqual(configure.returncode, 0, configure.stdout + configure.stderr)
                    result = subprocess.run(
                        ["cmake", "--build", str(build), "--target", "app", "-j", "2"],
                        capture_output=True, text=True, check=False,
                    )
                    self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("settings partition overlaps read-only flash", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
