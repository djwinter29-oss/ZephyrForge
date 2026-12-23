#!/usr/bin/env bash
set -euo pipefail

usage() {
	cat <<'EOF'
Usage: bash tools/firmware/flash.sh [--board esp32s3] [--storage sdmmc|sd-spi|none]
                                    [--ssh-authorized-key PEM_FILE | --without ssh-shell]
                                    [--port PORT] [--baud BAUD] [--dry-run]

Flash ZephyrForge through the USB-to-UART connector; build first if artifacts are missing.
Missing workspace, Python dependencies and build tools are prepared automatically.
  --storage     Image profile: sdmmc (default), sd-spi or none
  --board       ESP32 target (default: esp32s3)
  --ssh-authorized-key PEM_FILE  Public key to use when building the default SSH-enabled image
  --without ssh-shell  Build or flash the separate image without SSH
  --port PORT   Serial port, e.g. /dev/ttyUSB0 or COM4 (auto-detected if omitted)
  --baud BAUD   Positive upload baud rate (default: 460800)
  --dry-run     Validate prerequisites and print the command; do not flash
  -h, --help    Show this help

Close serial clients before flashing. Existing complete ESP images are reused; incomplete images are rebuilt.
Environment: PYTHON (default python3), VENV_DIR (default project-root .venv).
The venv is created/reused and dependencies installed, including for --dry-run.
Flashing replaces existing firmware; this script does not request a full-chip erase.
EOF
}

fail() {
	printf 'Error: %s\n' "$*" >&2
	exit 1
}

port=""
baud=460800
dry_run=false
board=esp32s3
storage=sdmmc
ssh_authorized_key=""
ssh_disabled=false
while (($#)); do
	case "$1" in
		--board|--port|--baud|--storage|--ssh-authorized-key|--without)
			(($# >= 2)) && [[ -n "$2" && "$2" != -* ]] ||
				fail "$1 requires a value"
			case "$1" in
				--board) board="$2" ;;
				--port) port="$2" ;;
				--baud) baud="$2" ;;
				--storage) storage="$2" ;;
				--ssh-authorized-key) ssh_authorized_key="$2" ;;
				--without)
					[[ "$2" == ssh-shell ]] || fail "--without only supports ssh-shell"
					ssh_disabled=true ;;
			esac
			shift 2
			;;
		--dry-run) dry_run=true; shift ;;
		-h|--help) usage; exit 0 ;;
		*) fail "Unknown argument: $1 (use --help)" ;;
	esac
done

[[ "$baud" =~ ^[1-9][0-9]*$ ]] || fail "--baud must be a positive integer"
if "$ssh_disabled" && [[ -n "$ssh_authorized_key" ]]; then
	fail "--ssh-authorized-key cannot be combined with --without ssh-shell"
fi
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
[[ "$board" == esp32s3 ]] || fail "--board must be esp32s3"
target=esp32s3_devkitc/esp32s3/procpu
build_name=firmware
toolchain=xtensa-espressif_esp32s3_zephyr-elf
case "$storage" in
	sdmmc)
		driver=SDHC_ESP32 ;;
	sd-spi) build_name+="-sd-spi"; driver=SPI_SDHC ;;
	none) build_name+="-no-storage"; driver=none ;;
	*) fail "--storage must be sdmmc, sd-spi or none" ;;
esac
if "$ssh_disabled"; then
	build_name+="-no-ssh-shell"
fi
build="$root/build/$build_name"
is_esp_image() {
	[[ -s "$1" ]] && [[ "$(od -An -tx1 -N1 "$1" | tr -d '[:space:]')" == "e9" ]]
}
needs_build=false
for artifact in zephyr.bin zephyr.elf .config runners.yaml; do
	[[ -s "$build/zephyr/$artifact" ]] || needs_build=true
done
is_esp_image "$build/zephyr/zephyr.bin" || needs_build=true
if [[ -f "$build/zephyr/.config" ]]; then
	if "$ssh_disabled"; then
		if grep -Fxq 'CONFIG_ZF_SSH_SHELL=y' "$build/zephyr/.config"; then
			needs_build=true
		fi
	else
		if ! grep -Fxq 'CONFIG_ZF_SSH_SHELL=y' "$build/zephyr/.config"; then
			needs_build=true
		fi
	fi
fi
[[ -z "$ssh_authorized_key" ]] || needs_build=true
source "$root/tools/firmware/internal/env.sh"
if [[ -z "$port" ]]; then
	port="$(python - <<'PY'
from serial.tools import list_ports

ports = []
for info in list_ports.comports():
    description = f"{info.description or ''} {info.hwid or ''}".lower()
    if info.vid == 0x10c4:
        score = 3
    elif info.vid in (0x1a86, 0x0403, 0x067b):
        score = 2
    elif info.vid is not None and "usb" in description and (
        "serial" in description or "uart" in description
    ):
        score = 1
    else:
        continue
    ports.append((score, info.device, info.description or "USB serial device"))

if not ports:
    raise SystemExit("Error: no likely USB serial port found; connect the board or specify --port.")

best_score = max(score for score, _, _ in ports)
matches = [(device, description) for score, device, description in ports if score == best_score]
if len(matches) != 1:
    choices = ", ".join(f"{device} ({description})" for device, description in matches)
    raise SystemExit(f"Error: multiple likely serial ports found: {choices}; specify --port.")

print(matches[0][0])
PY
)"
	[[ -n "$port" ]] || fail "Could not detect a serial port; specify --port."
	printf 'Auto-detected serial port: %s\n' "$port"
fi
if "$needs_build"; then
	printf 'Build artifacts are missing or incomplete; building %s firmware before upload.\n' "$storage"
	build_args=(--board "$board" --storage "$storage")
	if "$ssh_disabled"; then
		build_args+=(--without ssh-shell)
	elif [[ -n "$ssh_authorized_key" ]]; then
		build_args+=(--ssh-authorized-key "$ssh_authorized_key")
	else
		fail "SSH-enabled firmware needs --ssh-authorized-key PEM_FILE; or use --without ssh-shell"
	fi
	bash "$root/tools/firmware/build.sh" "${build_args[@]}"
fi
for artifact in zephyr.bin zephyr.elf .config runners.yaml; do
	[[ -s "$build/zephyr/$artifact" ]] || fail "Build did not produce $build/zephyr/$artifact"
done
is_esp_image "$build/zephyr/zephyr.bin" ||
	fail "Build did not produce a valid ESP image at $build/zephyr/zephyr.bin"
if "$ssh_disabled"; then
	if grep -Fxq 'CONFIG_ZF_SSH_SHELL=y' "$build/zephyr/.config"; then
		fail "Build still enables SSH; rebuild with --without ssh-shell"
	fi
elif ! grep -Fxq 'CONFIG_ZF_SSH_SHELL=y' "$build/zephyr/.config"; then
	fail "Build does not enable SSH; rebuild with --ssh-authorized-key PEM_FILE"
fi
grep -Fxq "CONFIG_BOARD_TARGET=\"$target\"" "$build/zephyr/.config" ||
	fail "Build is not for $target; rebuild for the selected target"
if [[ "$storage" == none ]]; then
	for feature in USBD_MSC_CLASS DISK_ACCESS FILE_SYSTEM; do
		if grep -Eq "^CONFIG_${feature}=(y|m)$" "$build/zephyr/.config"; then
			fail "Build does not match --storage none; rebuild the selected image"
		fi
	done
else
	grep -Fxq "CONFIG_$driver=y" "$build/zephyr/.config" ||
		fail "Build does not match --storage $storage; rebuild the selected image"
fi

command=(python -m west flash -d "$build" --no-rebuild -r esp32
	--esp-device "$port" --esp-baud-rate "$baud" --no-erase)

if "$dry_run"; then
	printf 'Dry run only (no device access): '
	printf '%q ' "${command[@]}"
	printf '\n'
	exit 0
fi

printf 'Flashing %s %s image on %s at %s baud; existing firmware will be replaced.\n' \
	"$board" "$storage" "$port" "$baud"
exec "${command[@]}"
