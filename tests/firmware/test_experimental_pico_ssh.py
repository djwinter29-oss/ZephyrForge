import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "tools/firmware/build.sh"
FILE = str(Path(__file__).resolve())


class ExperimentalPicoSshTests(unittest.TestCase):
    def test_wifi_ssh_defaults_and_overlays(self):
        cases = (
            (["--board", "pico_w", "--storage", "none", "--ssh-authorized-key", FILE], True, True),
            (["--board", "pico_w", "--storage", "none", "--without", "wifi"], True, False),
            (["--board", "pico_w", "--storage", "sd-spi", "--without", "ssh-shell"], True, False),
            (["--board", "pico_w", "--storage", "sdmmc", "--without", "ssh-shell"], True, False),
            (["--board", "pico_w", "--storage", "none", "--with", "ssh-shell",
              "--ssh-authorized-key", FILE, "--experimental-pico-ssh"], True, True),
            (["--board", "pico2_w", "--storage", "none", "--ssh-authorized-key", FILE], False, True),
            (["--board", "pico2_w", "--without", "ssh-shell"], False, False),
            (["--board", "esp32s3", "--ssh-authorized-key", FILE], False, False),
            (["--board", "esp32s3", "--without", "wifi"], False, False),
            (["--board", "pico", "--storage", "none"], False, False),
        )
        with tempfile.TemporaryDirectory() as directory:
            script_dir = Path(directory) / "tools/firmware"
            (script_dir / "internal").mkdir(parents=True)
            shutil.copyfile(BUILD, script_dir / "build.sh")
            (script_dir / "internal/env.sh").write_text('printf "%s\\n" "$overlay"\nexit 0\n')
            for arguments, entropy, ssh_overlay in cases:
                with self.subTest(arguments=arguments):
                    result = subprocess.run(
                        ["bash", str(script_dir / "build.sh"), *arguments],
                        capture_output=True, text=True, check=True,
                    )
                    overlays = result.stdout.strip().split(";")
                    self.assertEqual(
                        "boards/rpi_pico/wifi-entropy.overlay" in overlays, entropy,
                    )
                    self.assertEqual(
                        "boards/rpi_pico/ssh.overlay" in overlays, ssh_overlay,
                    )

    def test_requires_authorized_key_when_ssh_defaults_on(self):
        for board in ("esp32s3", "pico_w", "pico2_w"):
            with self.subTest(board=board):
                result = subprocess.run(
                    ["bash", str(BUILD), "--board", board, "--storage", "none"],
                    cwd=ROOT, capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("SSH requires --ssh-authorized-key", result.stderr)

    def test_rejects_pico_w_ssh_with_storage(self):
        for storage in ("sd-spi", "sdmmc"):
            with self.subTest(storage=storage):
                result = subprocess.run(
                    ["bash", str(BUILD), "--board", "pico_w", "--storage", storage,
                     "--ssh-authorized-key", FILE],
                    cwd=ROOT, capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Pico W SSH does not currently support SD storage", result.stderr)

    def test_legacy_option_requires_pico_w_without_storage(self):
        cases = (
            ["--board", "pico2_w", "--storage", "none", "--with", "ssh-shell",
             "--ssh-authorized-key", FILE],
            ["--board", "pico_w", "--storage", "sd-spi", "--with", "ssh-shell",
             "--ssh-authorized-key", FILE],
            ["--board", "pico_w", "--storage", "sdmmc", "--with", "ssh-shell",
             "--ssh-authorized-key", FILE],
            ["--board", "pico_w", "--storage", "none", "--without", "ssh-shell"],
        )
        for arguments in cases:
            with self.subTest(arguments=arguments):
                result = subprocess.run(
                    ["bash", str(BUILD), "--experimental-pico-ssh", *arguments],
                    cwd=ROOT, capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("requires Pico W without storage and with SSH enabled", result.stderr)


if __name__ == "__main__":
    unittest.main()
