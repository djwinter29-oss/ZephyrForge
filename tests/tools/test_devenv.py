"""Development environment setup checks."""

import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("devenv_setup", ROOT / "tools/devenv/setup.py")
SETUP = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SETUP)


class DevelopmentEnvironmentTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="zephyrforge devenv ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.target = self.root / "environment with spaces"
        self.python = self.target / ("Scripts/python.exe" if os.name == "nt" else "bin/python")

    def create_environment(self, target, with_pip):
        self.assertTrue(with_pip)
        self.python.parent.mkdir(parents=True)
        self.python.touch()
        (target / "pyvenv.cfg").touch()

    def test_create_and_refresh_with_workspace_requirements(self):
        workspace = self.root / "workspace"
        zephyr = workspace / "zephyr/scripts/requirements-base.txt"
        espressif = workspace / "modules/hal/espressif/zephyr/requirements.txt"
        for requirement in (zephyr, espressif):
            requirement.parent.mkdir(parents=True, exist_ok=True)
            requirement.touch()

        with mock.patch.object(SETUP.venv, "create", side_effect=self.create_environment) as create, \
                mock.patch.object(SETUP.subprocess, "run") as run:
            SETUP.main(["--venv", str(self.target), "--workspace", str(workspace)])
            SETUP.main(["--venv", str(self.target), "--workspace", str(workspace)])

        create.assert_called_once_with(self.target, with_pip=True)
        install = run.call_args_list[0].args[0]
        self.assertEqual(install[:5], [str(self.python), "-m", "pip", "install", "--upgrade"])
        self.assertIn(str(ROOT / "host/python"), install)
        for requirement in (ROOT / "tools/devenv/requirements.txt", zephyr, espressif):
            self.assertIn(str(requirement), install)
        self.assertEqual(run.call_args_list[1].args[0], [str(self.python), "-m", "pip", "check"])
        self.assertTrue(all(call.kwargs["check"] for call in run.call_args_list))

    def test_rejects_missing_workspace_requirements_before_creating_environment(self):
        with mock.patch.object(SETUP.venv, "create") as create, \
                mock.patch.object(SETUP.subprocess, "run") as run, \
                self.assertRaises(SystemExit):
            SETUP.main(["--venv", str(self.target), "--workspace", str(self.root)])
        create.assert_not_called()
        run.assert_not_called()

    def test_rejects_existing_directory_that_is_not_a_venv(self):
        self.target.mkdir()
        with mock.patch.object(SETUP.venv, "create") as create, \
                mock.patch.object(SETUP.subprocess, "run") as run, \
                self.assertRaises(SystemExit):
            SETUP.main(["--venv", str(self.target)])
        create.assert_not_called()
        run.assert_not_called()

    def test_install_failure_stops_setup(self):
        with mock.patch.object(SETUP.venv, "create", side_effect=self.create_environment), \
                mock.patch.object(SETUP.subprocess, "run",
                                  side_effect=subprocess.CalledProcessError(1, "pip")) as run, \
                self.assertRaises(subprocess.CalledProcessError):
            SETUP.main(["--venv", str(self.target)])
        self.assertEqual(run.call_count, 1)


if __name__ == "__main__":
    unittest.main()
