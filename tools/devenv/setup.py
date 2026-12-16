#!/usr/bin/env python3
"""Create or refresh a development environment without changing the Zephyr workspace."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import venv


ROOT = Path(__file__).resolve().parents[2]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--venv", type=Path, default=ROOT / ".venv",
                        help="environment directory (default: project-root .venv)")
    firmware = parser.add_mutually_exclusive_group()
    firmware.add_argument("--workspace", type=Path,
                          help="initialized Zephyr workspace for firmware build and native test dependencies")
    firmware.add_argument("--firmware-bootstrap", action="store_true",
                          help="prepare a firmware-compatible environment with west before workspace initialization")
    args = parser.parse_args(argv)
    target = args.venv.resolve()

    requirements = [ROOT / "tools/devenv/requirements.txt"]
    if args.workspace is not None:
        workspace = args.workspace.resolve()
        requirements.extend((workspace / "zephyr/scripts/requirements-base.txt",
                             workspace / "modules/hal/espressif/zephyr/requirements.txt"))
    for requirement in requirements:
        if not requirement.is_file():
            parser.error(f"missing requirements file: {requirement}")

    if target.exists():
        if not target.is_dir() or not (target / "pyvenv.cfg").is_file():
            parser.error(f"environment path exists but is not a virtual environment: {target}")
    else:
        if (args.workspace is not None or args.firmware_bootstrap) and sys.version_info < (3, 12):
            parser.error("firmware requires Python 3.12 or newer; choose a compatible interpreter")
        venv.create(target, with_pip=True)

    python = target / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    if not python.is_file():
        parser.error(f"virtual environment Python is missing: {python}")
    if args.firmware_bootstrap and not (python.parent / "activate").is_file():
        parser.error(f"virtual environment activation script is missing: {python.parent / 'activate'}")
    if args.workspace is not None or args.firmware_bootstrap:
        subprocess.run([str(python), "-c",
                        'import sys; sys.version_info >= (3, 12) or '
                        'sys.exit("Firmware requires Python 3.12 or newer in the selected virtual environment.")'],
                       check=True)
    command = [str(python), "-m", "pip", "install", "--disable-pip-version-check", "--no-input", "--upgrade"]
    if args.firmware_bootstrap:
        subprocess.run([*command, "west"], check=True)
        print(f"Firmware bootstrap environment ready: {target}")
        return
    command.extend(("--editable", str(ROOT / "host/python")))
    for requirement in requirements:
        command.extend(("-r", str(requirement)))
    subprocess.run(command, check=True)
    subprocess.run([str(python), "-m", "pip", "check"], check=True)
    print(f"Development environment ready: {target}")
    if args.workspace is None:
        print("For firmware builds and native tests, rerun with --workspace pointing to an initialized workspace.")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(f"Error: environment setup failed (exit {error.returncode}).")
