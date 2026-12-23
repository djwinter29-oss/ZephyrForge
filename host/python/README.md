# Run the Python dashboard

[Documentation](https://github.com/djwinter29-oss/ZephyrForge/blob/main/docs/README.md) / [Dashboards](https://github.com/djwinter29-oss/ZephyrForge/blob/main/host/README.md) / Python

The Python host provides a local dashboard and command-line access over USB HID.

## Install

Use Python 3.10 or newer in a virtual environment:

```sh
python -m venv .venv
```

Activate it with `source .venv/bin/activate` on Linux/macOS or `.venv\Scripts\Activate.ps1` in Windows PowerShell, then:

```sh
python -m pip install zephyrforge
zephyrforge web
```

Open **http://127.0.0.1:8001/**. The wheel includes the dashboard assets; Node.js and .NET are not required.
Native HID access still requires the operating system's usual libraries, drivers, and permissions.
The dashboard displays the installed distribution version, matching `pip show zephyrforge`, for wheels and editable
installs. Uninstalled source checkouts report `0.0.0-debug`.

You can also install a wheel downloaded from
[GitHub Releases](https://github.com/djwinter29-oss/ZephyrForge/releases/latest).
Then [connect a board](https://github.com/djwinter29-oss/ZephyrForge/blob/main/host/README.md#connect-over-usb). On Linux, set up
[HID permissions](https://github.com/djwinter29-oss/ZephyrForge/blob/main/host/README.md#linux-usb-permissions) if needed.

### Run from a source checkout

From the repository root:

```sh
bash tools/host/run-python.sh web
```

The wrapper reuses its virtual environment, refreshes the editable installation and version metadata, and checks
HID permissions. It defaults to `web` when no command is given and does not launch with stale metadata if
installation fails. Stop an already-running host before relaunching.

## Commands

```sh
zephyrforge web
zephyrforge web --port 8011
zephyrforge status
zephyrforge status --serial SERIAL
zephyrforge reboot --serial SERIAL --confirm
python -m zephyrforge --help
```

`status` prints JSON diagnostics from the reports received within a five-second collection window; unavailable
fields remain `null`. It includes self-test status when the board advertises that capability, without extending
the collection window. `reboot` requires explicit confirmation and uses the board's saved settings.
All three commands accept either `--serial SERIAL` or `--device-path PATH` to select a board.
The server always binds to `127.0.0.1`.

## Development

See the [HTTP API](https://github.com/djwinter29-oss/ZephyrForge/blob/main/docs/reference/http-api.md) for client integration and
[host development](https://github.com/djwinter29-oss/ZephyrForge/blob/main/docs/development/host-development.md#python-host-checks-and-packaging) for editable installs,
tests, versions, and packaging.

## License

The package uses the **BSD-3-Clause** license. Its [package license](https://github.com/djwinter29-oss/ZephyrForge/blob/main/host/python/LICENSE)
mirrors the [repository license](https://github.com/djwinter29-oss/ZephyrForge/blob/main/LICENSE) and is included in
built wheels; keep both copies identical.
