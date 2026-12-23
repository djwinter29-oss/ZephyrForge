import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "tools/firmware/build.sh"
FLASH = ROOT / "tools/firmware/flash.sh"
FILE = str(Path(__file__).resolve())


class ExperimentalPicoSshTests(unittest.TestCase):
    def test_all_wireless_pico_profiles_explicitly_enable_ssh(self):
        with tempfile.TemporaryDirectory() as directory:
            script_dir = Path(directory) / "tools/firmware"
            (script_dir / "internal").mkdir(parents=True)
            shutil.copyfile(BUILD, script_dir / "build.sh")
            (script_dir / "internal/env.sh").write_text(
                'printf "%s\\n" "$build" "${kconfig[@]}"\nexit 0\n'
            )
            for board in ("pico_w", "pico2_w"):
                for storage, suffix in (("sdmmc", ""), ("sd-spi", "-sd-spi"), ("none", "-no-storage")):
                    for disabled in (False, True):
                        with self.subTest(board=board, storage=storage, disabled=disabled):
                            arguments = ["--board", board, "--storage", storage]
                            if disabled:
                                arguments += ["--without", "ssh-shell"]
                            else:
                                arguments += ["--ssh-authorized-key", FILE]
                            result = subprocess.run(
                                ["bash", str(script_dir / "build.sh"), *arguments],
                                capture_output=True, text=True, check=True,
                            )
                            lines = result.stdout.splitlines()
                            self.assertEqual(lines[0], f"firmware-{board}{suffix}" +
                                             ("-no-ssh-shell" if disabled else ""))
                            self.assertIn(f"-DCONFIG_ZF_SSH_SHELL={'n' if disabled else 'y'}", lines)
                            self.assertNotIn(f"-DCONFIG_ZF_SSH_SHELL={'y' if disabled else 'n'}", lines)

    def test_wifi_ssh_defaults_and_overlays(self):
        cases = (
            (["--board", "pico_w", "--storage", "none", "--ssh-authorized-key", FILE], "rp2040", True),
            (["--board", "pico_w", "--storage", "none", "--without", "wifi"], "rp2040", True),
            (["--board", "pico_w", "--storage", "sd-spi", "--without", "ssh-shell"], "rp2040", True),
            (["--board", "pico_w", "--storage", "sdmmc", "--without", "ssh-shell"], "rp2040", True),
            (["--board", "pico_w", "--storage", "sd-spi", "--ssh-authorized-key", FILE], "rp2040", True),
            (["--board", "pico_w", "--storage", "sdmmc", "--ssh-authorized-key", FILE], "rp2040", True),
            (["--board", "pico_w", "--storage", "none", "--with", "ssh-shell",
              "--ssh-authorized-key", FILE, "--experimental-pico-ssh"], "rp2040", True),
            (["--board", "pico2_w", "--storage", "none", "--ssh-authorized-key", FILE], "rp2350", False),
            (["--board", "pico2_w", "--without", "ssh-shell"], "rp2350", False),
            (["--board", "esp32s3", "--ssh-authorized-key", FILE], None, False),
            (["--board", "esp32s3", "--without", "wifi"], None, False),
            (["--board", "pico", "--storage", "none"], "rp2040", False),
            (["--board", "pico2", "--storage", "none"], "rp2350", False),
        )
        with tempfile.TemporaryDirectory() as directory:
            script_dir = Path(directory) / "tools/firmware"
            (script_dir / "internal").mkdir(parents=True)
            shutil.copyfile(BUILD, script_dir / "build.sh")
            (script_dir / "internal/env.sh").write_text('printf "%s\\n" "$overlay"\nexit 0\n')
            for arguments, soc, pico_w in cases:
                with self.subTest(arguments=arguments):
                    result = subprocess.run(
                        ["bash", str(script_dir / "build.sh"), *arguments],
                        capture_output=True, text=True, check=True,
                    )
                    overlays = result.stdout.strip().split(";")
                    self.assertEqual("boards/rpi_pico/pico-w.overlay" in overlays, pico_w)
                    if soc:
                        self.assertIn("boards/rpi_pico/board.overlay", overlays)
                        self.assertIn(f"boards/rpi_pico/soc/{soc}.overlay", overlays)
                    self.assertNotIn("boards/rpi_pico/ssh.overlay", overlays)

    def test_requires_authorized_key_when_ssh_defaults_on(self):
        for board in ("esp32s3", "pico_w", "pico2_w"):
            for storage in ("sdmmc", "sd-spi", "none"):
                with self.subTest(board=board, storage=storage):
                    result = subprocess.run(
                        ["bash", str(BUILD), "--board", board, "--storage", storage],
                        cwd=ROOT, capture_output=True, text=True, check=False,
                    )
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("SSH requires --ssh-authorized-key", result.stderr)

    def test_rejects_key_when_ssh_is_disabled(self):
        for option in ("ssh-shell", "wifi"):
            with self.subTest(option=option):
                result = subprocess.run(
                    ["bash", str(BUILD), "--without", option, "--ssh-authorized-key", FILE],
                    cwd=ROOT, capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("requires SSH and Wi-Fi to be enabled", result.stderr)

    def test_legacy_option_requires_pico_w_without_storage(self):
        cases = (
            ["--board", "pico2_w", "--storage", "none", "--ssh-authorized-key", FILE],
            ["--board", "pico_w", "--storage", "sd-spi", "--ssh-authorized-key", FILE],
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


class FlashSshTests(unittest.TestCase):
    def test_selects_ssh_profile_and_rebuilds_for_supplied_key(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script_dir = root / "tools/firmware"
            (script_dir / "internal").mkdir(parents=True)
            shutil.copyfile(FLASH, script_dir / "flash.sh")
            (script_dir / "internal/env.sh").write_text(":\n")
            (script_dir / "build.sh").write_text(
                'printf "build: %s\\n" "$*"\n'
                f'printf "CONFIG_ZF_SSH_SHELL=y\\n" >> "{root}/build/firmware/zephyr/.config"\n'
            )
            for name in ("firmware", "firmware-no-ssh-shell"):
                image = root / "build" / name / "zephyr"
                image.mkdir(parents=True)
                (image / "zephyr.bin").write_bytes(b"\xe9")
                (image / "zephyr.elf").write_bytes(b"elf")
                (image / "runners.yaml").write_text("runners\n")
                (image / ".config").write_text(
                    'CONFIG_BOARD_TARGET="esp32s3_devkitc/esp32s3/procpu"\nCONFIG_SDHC_ESP32=y\n'
                )
            command = ["bash", str(script_dir / "flash.sh"), "--port", "/dev/test", "--dry-run"]
            result = subprocess.run(command, capture_output=True, text=True, check=False)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("SSH-enabled firmware needs --ssh-authorized-key", result.stderr)

            result = subprocess.run(command + ["--without", "ssh-shell"], capture_output=True, text=True, check=True)
            self.assertIn("firmware-no-ssh-shell", result.stdout)
            self.assertNotIn("build:", result.stdout)

            result = subprocess.run(command + ["--ssh-authorized-key", FILE],
                                    capture_output=True, text=True, check=True)
            self.assertIn("build: --board esp32s3 --storage sdmmc --ssh-authorized-key", result.stdout)


if __name__ == "__main__":
    unittest.main()
