#!/usr/bin/env bash
set -euo pipefail
board=esp32s3
storage=sdmmc
conf=prj.conf
disabled=()
enabled=()
benchmark_chunk_size=""
ssh_authorized_key=""
experimental_pico_ssh=false
module_names=(wifi bluetooth ssh-shell uart-shell cpu-load temperature usb-msc benchmark led)
module_symbols=(
	WIFI BLUETOOTH SSH_SHELL UART_SHELL CPU_LOAD TEMPERATURE
	USB_MSC STORAGE_BENCHMARK LED
)

module_symbol()
{
	local i

	for i in "${!module_names[@]}"; do
		if [[ "${module_names[$i]}" == "$1" ]]; then
			printf '%s' "${module_symbols[$i]}"
			return 0
		fi
	done
	return 1
}

while (($#)); do
	case "$1" in
		--board)
			(($# >= 2)) || { printf 'Error: --board requires a supported board name (see --help).\n' >&2; exit 1; }
			board="$2"; shift 2 ;;
		--storage)
			(($# >= 2)) || { printf 'Error: --storage requires sdmmc, sd-spi or none.\n' >&2; exit 1; }
			storage="$2"; shift 2 ;;
		--without)
			(($# >= 2)) || { printf 'Error: --without requires a module name.\n' >&2; exit 1; }
			module_symbol "$2" >/dev/null || {
				printf 'Error: unknown optional module: %s\n' "$2" >&2
				exit 1
			}
			disabled+=("$2")
			shift 2 ;;
		--with)
			(($# >= 2)) || { printf 'Error: --with requires a module name.\n' >&2; exit 1; }
			module_symbol "$2" >/dev/null || {
				printf 'Error: unknown optional module: %s\n' "$2" >&2
				exit 1
			}
			enabled+=("$2")
			shift 2 ;;
		--ssh-authorized-key)
			(($# >= 2)) || { printf 'Error: --ssh-authorized-key requires a PEM public key file.\n' >&2; exit 1; }
			[[ -f "$2" ]] || { printf 'Error: SSH public key file not found: %s\n' "$2" >&2; exit 1; }
			ssh_authorized_key="$(realpath "$2")"
			[[ "$ssh_authorized_key" != *\"* && "$ssh_authorized_key" != *\\* &&
			   "$ssh_authorized_key" != *$'\n'* && "$ssh_authorized_key" != *';'* ]] || {
				printf 'Error: unsupported characters in SSH public key path.\n' >&2; exit 1;
			}
			shift 2 ;;
		--experimental-pico-ssh)
			experimental_pico_ssh=true
			shift ;;
		--benchmark-chunk-size)
			(($# >= 2)) || { printf 'Error: --benchmark-chunk-size requires a byte count.\n' >&2; exit 1; }
			if [[ ! "$2" =~ ^[0-9]+$ ]]; then
				printf 'Error: benchmark chunk size must be a multiple of 4 from 4096 to 32768.\n' >&2
				exit 1
			fi
			benchmark_chunk_size=$((10#$2))
			((benchmark_chunk_size >= 4096 && benchmark_chunk_size <= 32768 && benchmark_chunk_size % 4 == 0)) || {
				printf 'Error: benchmark chunk size must be a multiple of 4 from 4096 to 32768.\n' >&2
				exit 1
			}
			shift 2 ;;
		-h|--help)
			printf '%s\n' \
				'Usage: bash tools/firmware/build.sh [--board BOARD] [--storage PROFILE]' \
				'       [--with MODULE | --without MODULE] (repeatable)' \
				'       [--benchmark-chunk-size BYTES]' \
				'       [--ssh-authorized-key PEM_FILE] (required when SSH is enabled)' \
				'       [--experimental-pico-ssh] (legacy Pico W no-storage option)' \
				'       Boards: esp32s3 pico pico_w pico2 pico2_w blackpill_f411ce nucleo_h753zi' \
				'       Modules: wifi bluetooth ssh-shell uart-shell cpu-load temperature' \
				'               usb-msc benchmark led'
			exit 0 ;;
		*) printf 'Error: unknown argument: %s\n' "$1" >&2; exit 1 ;;
	esac
done
case "$storage" in
	sdmmc) build=firmware; mode=sdmmc ;;
	sd-spi) build=firmware-sd-spi; mode=sd_spi ;;
	none) build=firmware-no-storage ;;
	*) printf 'Error: --storage must be sdmmc, sd-spi or none.\n' >&2; exit 1 ;;
esac
case "$board" in
	esp32s3) target=esp32s3_devkitc/esp32s3/procpu; family=esp32s3
		conf+=";boards/esp32s3/board.conf"
		toolchain=xtensa-espressif_esp32s3_zephyr-elf ;;
	pico) target=rpi_pico/rp2040; soc=rp2040 ;;
	pico_w) target=rpi_pico/rp2040/w; soc=rp2040 ;;
	pico2) target=rpi_pico2/rp2350a/m33; soc=rp2350 ;;
	pico2_w) target=rpi_pico2/rp2350a/m33/w; soc=rp2350 ;;
	blackpill_f411ce) target=blackpill_f411ce/stm32f411xe; family="$board"; toolchain=arm-zephyr-eabi
		build="${build/firmware/firmware-$board}" ;;
	nucleo_h753zi) target=nucleo_h753zi/stm32h753xx; family="$board"; toolchain=arm-zephyr-eabi
		build="${build/firmware/firmware-$board}" ;;
	*) printf 'Error: unsupported --board: %s (see --help).\n' "$board" >&2; exit 1 ;;
esac
ssh_shell=false
if [[ " ${enabled[*]} " == *" ssh-shell "* ]] ||
   { [[ "$board" == esp32s3 || "$board" == pico_w || "$board" == pico2_w ]] &&
     [[ " ${disabled[*]} " != *" wifi "* && " ${disabled[*]} " != *" ssh-shell "* ]]; }; then
	ssh_shell=true
fi
if "$ssh_shell"; then
	[[ -n "$ssh_authorized_key" ]] || {
		printf 'Error: SSH requires --ssh-authorized-key PEM_FILE; use --without ssh-shell to disable SSH.\n' >&2
		exit 1
	}
elif [[ -n "$ssh_authorized_key" ]]; then
	printf 'Error: --ssh-authorized-key requires SSH and Wi-Fi to be enabled.\n' >&2
	exit 1
fi
if "$experimental_pico_ssh"; then
	if [[ "$board" != pico_w || "$storage" != none ]] || ! "$ssh_shell"; then
		printf 'Error: --experimental-pico-ssh requires Pico W without storage and with SSH enabled.\n' >&2
		exit 1
	fi
fi
if [[ "$board" == pico_w && "$storage" != none ]] && "$ssh_shell"; then
	printf 'Error: Pico W SSH does not currently support SD storage; use --storage none or --without ssh-shell.\n' >&2
	exit 1
fi
[[ "$board" != pico* ]] || family=rpi_pico
# Overlays describe hardware: family board, Pico SoC flash layout, then SD card wiring. Kconfig enables each module
# whose hardware the devicetree describes.
overlay="boards/$family/board.overlay"
[[ -z "${soc:-}" ]] || overlay+=";boards/$family/soc/$soc.overlay"
[[ "$storage" == none ]] || overlay+=";boards/$family/storage/$mode.overlay"
if [[ "$board" == pico_w ]]; then
	overlay+=";boards/rpi_pico/wifi-entropy.overlay"
fi
if "$ssh_shell" && [[ "$board" == pico_w || "$board" == pico2_w ]]; then
	overlay+=";boards/rpi_pico/ssh.overlay"
fi
if [[ "$board" == pico* ]]; then
	build="${build/firmware/firmware-$board}"
	toolchain=arm-zephyr-eabi
fi
seen_modules=" "
for feature in "${enabled[@]}" "${disabled[@]}"; do
	if [[ "$seen_modules" == *" $feature "* ]]; then
		printf 'Error: module %s was specified more than once.\n' "$feature" >&2
		exit 1
	fi
	seen_modules+="$feature "
done
kconfig=()
if "$experimental_pico_ssh"; then
	build+="-experimental-pico-ssh"
fi
if [[ -n "$ssh_authorized_key" ]]; then
	kconfig+=("-DCONFIG_ZF_SSH_AUTHORIZED_KEY_FILE=\"$ssh_authorized_key\"")
	# SSH needs Curve25519 alongside Bluetooth's P-256; use the software backend for both.
	kconfig+=("-DCONFIG_MBEDTLS_PSA_P256M_DRIVER_ENABLED=n")
fi
# Keep customized images separate from the default directories used by flashing and release wrappers.
for i in "${!module_names[@]}"; do
	feature=${module_names[$i]}
	symbol=${module_symbols[$i]}
	if [[ " ${disabled[*]} " == *" $feature "* ]]; then
		kconfig+=("-DCONFIG_ZF_$symbol=n")
		build+="-no-$feature"
	elif [[ " ${enabled[*]} " == *" $feature "* ]]; then
		kconfig+=("-DCONFIG_ZF_$symbol=y")
		build+="-with-$feature"
	fi
done
if [[ -n "$benchmark_chunk_size" ]]; then
	kconfig+=("-DCONFIG_ZF_STORAGE_BENCHMARK_CHUNK_SIZE=$benchmark_chunk_size")
	build+="-benchmark-$benchmark_chunk_size"
fi
export ZEPHYRFORGE_VALIDATE_BUILD_CONFIG=1
source "$(dirname "${BASH_SOURCE[0]}")/internal/env.sh"
unset ZEPHYRFORGE_VALIDATE_BUILD_CONFIG
if [[ "$board" == pico* ]]; then
	bash "$root/tools/firmware/internal/check-pico-pio.sh" "$workspace/modules/hal/rpi_pico"
fi
cache="$root/build/$build/CMakeCache.txt"
if [[ -f "$cache" ]]; then
	cached_build="$(sed -n 's/^APPLICATION_BINARY_DIR:PATH=//p' "$cache")"
	cached_sdk="$(sed -n 's/^ZEPHYR_SDK_INSTALL_DIR:[^=]*=//p' "$cache")"
	cached_sdk_cmake="$(sed -n 's/^Zephyr-sdk_DIR:[^=]*=//p' "$cache")"
	cached_zephyr_base="$(sed -n 's/^ZEPHYR_BASE:[^=]*=//p' "$cache")"
	cached_zephyr_dir="$(sed -n 's/^Zephyr_DIR:[^=]*=//p' "$cache")"
	cached_home="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$cache")"
	cached_toolchain="$(sed -n 's/^ZEPHYR_TOOLCHAIN_VARIANT:[^=]*=//p' "$cache")"
	cached_compiler="$(sed -n 's/^CMAKE_C_COMPILER:[^=]*=//p' "$cache")"
	expected_compiler="$ZEPHYR_SDK_INSTALL_DIR/gnu/$toolchain/bin/$toolchain-gcc"
	expected_zephyr_dir="$ZEPHYR_BASE/share/zephyr-package/cmake"
	needs_pristine=false
	if [[ -n "$cached_build" && "$cached_build" != "$root/build/$build" ]]; then
		printf 'Build directory moved; cleaning %s before rebuilding.\n' "$root/build/$build"
		needs_pristine=true
	fi
	if [[ -n "$cached_home" && "$cached_home" != "$root/firmware" ]]; then
		printf 'Build system changed; cleaning %s before rebuilding.\n' "$root/build/$build"
		needs_pristine=true
	fi
	if [[ -n "$cached_zephyr_base" && "$cached_zephyr_base" != "$ZEPHYR_BASE" ]] ||
		[[ -n "$cached_zephyr_dir" && "$cached_zephyr_dir" != "$expected_zephyr_dir" ]]; then
		printf 'Zephyr installation changed; cleaning %s before rebuilding.\n' "$root/build/$build"
		needs_pristine=true
	fi
	if [[ -n "$cached_sdk" && "$cached_sdk" != "$ZEPHYR_SDK_INSTALL_DIR" ]] ||
		[[ -n "$cached_sdk_cmake" && "$cached_sdk_cmake" != "$ZEPHYR_SDK_INSTALL_DIR/cmake" ]] ||
		[[ -n "$cached_toolchain" && "$cached_toolchain" != zephyr ]] ||
		[[ -n "$cached_compiler" && "$cached_compiler" != "$expected_compiler" ]]; then
		printf 'Build toolchain changed; cleaning %s before rebuilding.\n' "$root/build/$build"
		needs_pristine=true
	fi
	# CMake keeps earlier Kconfig overrides, which would silently survive a changed request.
	cached_kconfig="$(sed -En 's/^CLI_(CONFIG_(ZF_[A-Z0-9_]*|MBEDTLS_PSA_P256M_DRIVER_ENABLED)):[^=]*=/-D\1=/p' \
		"$cache" | sort)"
	if [[ "$cached_kconfig" != "$(printf '%s\n' "${kconfig[@]}" | sed '/^$/d' | sort)" ]]; then
		printf 'Module selection changed; cleaning %s before rebuilding.\n' "$root/build/$build"
		needs_pristine=true
	fi
	if "$needs_pristine"; then
		cmake "-DBINARY_DIR=$root/build/$build" "-DSOURCE_DIR=$root/firmware" \
			-P "$ZEPHYR_BASE/cmake/pristine.cmake"
	fi
fi
source_commit="$(git -C "$root" rev-parse HEAD)"
if [[ -z "$(git -C "$root" status --porcelain)" ]]; then
	source_dirty=false
else
	source_dirty=true
fi
radio_firmware_hash=""
radio_clm_hash=""
if [[ "$board" == *_w ]]; then
	radio_firmware_hash="$(sha256sum "$workspace/modules/hal/infineon/zephyr/blobs/img/whd/resources/firmware/COMPONENT_43439/43439A0.bin" |
		awk '{print $1}')"
	radio_clm_hash="$(sha256sum "$workspace/modules/hal/infineon/zephyr/blobs/img/whd/resources/clm/COMPONENT_43439/COMPONENT_MURATA-1YN/43439A0.clm_blob" |
		awk '{print $1}')"
fi
build_dir="$root/build/$build"
build_identity="$build_dir/zephyrforge-build-info.txt"
image_file=zephyr.bin
[[ "$board" != pico* ]] || image_file=zephyr.uf2
mkdir -p "$build_dir"
rm -f "$build_identity" "$build_identity.tmp"
release_build=false
if [[ "${ZEPHYRFORGE_RELEASE_BUILD:-0}" == 1 ||
	"${GITHUB_REF_TYPE:-}" == tag && "${GITHUB_EVENT_NAME:-}" == push ]]; then
	release_build=true
fi
if "$release_build" && "$source_dirty"; then
	printf 'Error: tagged release builds require a clean ZephyrForge source tree.\n' >&2
	exit 1
fi
python -m west manifest --freeze -o "$build_dir/west-manifest.yml"
input_args=(--root "$root" --workspace "$workspace" --sdk "$ZEPHYR_SDK_INSTALL_DIR"
	--toolchain "$toolchain")
if [[ -n "$ssh_authorized_key" ]]; then
	input_args+=(--ssh-authorized-key "$ssh_authorized_key")
fi
if "$release_build"; then
	input_args+=(--strict)
fi
python "$root/tools/firmware/internal/build-inputs.py" "${input_args[@]}" \
	--output "$build_dir/dependency-inputs.initial.json"
python -m pip list --format=json | python -c '
import json
import sys

packages = json.load(sys.stdin)
for package in sorted(packages, key=lambda item: item["name"].lower()):
    print("{}=={}".format(package["name"], package["version"]))
' > "$build_dir/python-tooling.lock"
if ! grep -Eiq '^west==[^[:space:]]+$' "$build_dir/python-tooling.lock"; then
	printf 'Error: Python tooling inventory does not contain west.\n' >&2
	exit 1
fi
# Select configuration explicitly because Zephyr does not discover nested board folders.
python -m west build --cmake-only --pristine auto --no-sysbuild -b "$target" "$root/firmware" \
  -d "$root/build/$build" -- \
  -DCONF_FILE="$conf" \
  -DDTC_OVERLAY_FILE="$overlay" \
  -DZEPHYR_SDK_INSTALL_DIR="$ZEPHYR_SDK_INSTALL_DIR" \
  -DZEPHYR_TOOLCHAIN_VARIANT=zephyr \
  -DZEPHYRFORGE_VERSION="${ZEPHYRFORGE_VERSION:-}" \
  "${kconfig[@]}"
# Kconfig owns module dependencies and hardware availability; it drops a requested value it cannot honor with
# only a warning, so fail before compiling when the resolved configuration differs from the request.
config="$build_dir/zephyr/.config"
if "$experimental_pico_ssh" && ! grep -Fxq 'CONFIG_ZF_PICO_EXPERIMENTAL_ENTROPY=y' "$config"; then
	printf 'Error: experimental Pico entropy could not be enabled.\n' >&2
	exit 1
fi
for i in "${!module_names[@]}"; do
	feature=${module_names[$i]}
	symbol=CONFIG_ZF_${module_symbols[$i]}
	if [[ " ${enabled[*]} " == *" $feature "* ]] && ! grep -Fxq "$symbol=y" "$config"; then
		printf 'Error: %s is unavailable for this board, storage profile or module selection.\n' "$feature" >&2
		exit 1
	fi
	if [[ " ${disabled[*]} " == *" $feature "* ]] && grep -Fxq "$symbol=y" "$config"; then
		printf 'Error: %s could not be disabled.\n' "$feature" >&2
		exit 1
	fi
done
devicetree="$build_dir/zephyr/zephyr.dts"
for input in "$config" "$devicetree"; do
	if [[ ! -s "$input" ]]; then
		printf 'Error: build did not generate required input receipt file: %s\n' "$input" >&2
		exit 1
	fi
done
if [[ -n "$benchmark_chunk_size" ]] &&
	! grep -Fxq "CONFIG_ZF_STORAGE_BENCHMARK_CHUNK_SIZE=$benchmark_chunk_size" "$config"; then
	printf 'Error: --benchmark-chunk-size requires the benchmark module.\n' >&2
	exit 1
fi
python -m west build -d "$root/build/$build"
python "$root/tools/firmware/internal/build-inputs.py" "${input_args[@]}" \
	--output "$build_dir/dependency-inputs.json"
if ! cmp -s "$build_dir/dependency-inputs.initial.json" "$build_dir/dependency-inputs.json"; then
	printf 'Error: dependency or SDK inputs changed during the build; no identity receipt will be issued.\n' >&2
	diff -u "$build_dir/dependency-inputs.initial.json" "$build_dir/dependency-inputs.json" >&2 || true
	diff -u "$build_dir/dependency-inputs.initial.sdk-files" "$build_dir/dependency-inputs.sdk-files" >&2 || true
	exit 1
fi
if [[ "$(sha256sum "$root/tools/devenv/requirements.txt" | awk '{print $1}')" != "$python_requirements_hash" ]]; then
	printf 'Error: Python requirements changed during the build; no identity receipt will be issued.\n' >&2
	exit 1
fi
rm -f "$build_dir/dependency-inputs.initial.json" "$build_dir/dependency-inputs.initial.sdk-files" "$build_dir/dependency-inputs.sdk-files"
if "$release_build" && [[ "$(git -C "$root" rev-parse HEAD)" != "$source_commit" ||
	-n "$(git -C "$root" status --porcelain)" ]]; then
	printf 'Error: release source changed during the build; no identity receipt will be issued.\n' >&2
	exit 1
fi
# Record the version CMake generated, which is the default when ZEPHYRFORGE_VERSION is unset.
firmware_version="$(sed -n 's/^#define ZEPHYRFORGE_VERSION "\(.*\)"/\1/p' "$build_dir/zephyrforge/app/version.h")"
[[ -n "$firmware_version" ]] || {
	printf 'Error: the build did not generate a firmware version.\n' >&2
	exit 1
}
image_hash="$(sha256sum "$build_dir/zephyr/$image_file" | awk '{print $1}')"
elf_hash="$(sha256sum "$build_dir/zephyr/zephyr.elf" | awk '{print $1}')"
config_hash="$(sha256sum "$config" | awk '{print $1}')"
devicetree_hash="$(sha256sum "$devicetree" | awk '{print $1}')"
manifest_hash="$(sha256sum "$build_dir/west-manifest.yml" | awk '{print $1}')"
python_lock_hash="$(sha256sum "$build_dir/python-tooling.lock" | awk '{print $1}')"
dependency_inputs_hash="$(sha256sum "$build_dir/dependency-inputs.json" | awk '{print $1}')"
patch_set_hash="$(cd "$root" && find patches/zephyr/v4.5.0 -type f -print0 |
	sort -z | xargs -0 sha256sum | sha256sum | awk '{print $1}')"
compiler="$ZEPHYR_SDK_INSTALL_DIR/gnu/$toolchain/bin/$toolchain-gcc"
compiler_version="$("$compiler" --version | sed -n '1p')"
python_version="$(python --version 2>&1)"
pip_version="$(python -m pip --version)"
west_version_output="$(python -m west --version)"
cmake_version="$(cmake --version | sed -n '1p')"
ninja_version="$(ninja --version)"
dtc_version="$(dtc --version | sed -n '1p')"
sdk_version="$(<"$ZEPHYR_SDK_INSTALL_DIR/sdk_version")"
{
	printf 'FIRMWARE_VERSION=%s\nSOURCE_COMMIT=%s\nSOURCE_DIRTY=%s\nBOARD=%s\nTARGET=%s\nSTORAGE=%s\nIMAGE_SHA256=%s\n' \
		"$firmware_version" "$source_commit" "$source_dirty" "$board" "$target" "$storage" "$image_hash"
	printf 'ELF_SHA256=%s\n' "$elf_hash"
	printf 'WEST_MANIFEST_SHA256=%s\nCONFIG_SHA256=%s\nDEVICETREE_SHA256=%s\n' \
		"$manifest_hash" "$config_hash" "$devicetree_hash"
	printf 'PYTHON_TOOLING_LOCK_SHA256=%s\nPATCH_SET_SHA256=%s\n' "$python_lock_hash" "$patch_set_hash"
	printf 'DEPENDENCY_INPUTS_SHA256=%s\nPYTHON_REQUIREMENTS_SHA256=%s\nSOURCE_SDK_INPUTS_VERIFIED=%s\n' \
		"$dependency_inputs_hash" "$python_requirements_hash" "$release_build"
	printf 'COMPILER=%s\nCOMPILER_VERSION=%s\nPYTHON_VERSION=%s\nPIP_VERSION=%s\n' \
		"$compiler" "$compiler_version" "$python_version" "$pip_version"
	printf 'WEST_VERSION=%s\nCMAKE_VERSION=%s\nNINJA_VERSION=%s\nDTC_VERSION=%s\nSDK_VERSION=%s\n' \
		"$west_version_output" "$cmake_version" "$ninja_version" "$dtc_version" "$sdk_version"
	if [[ -n "$radio_firmware_hash" ]]; then
		printf 'RADIO_FIRMWARE_SHA256=%s\nRADIO_CLM_SHA256=%s\n' "$radio_firmware_hash" "$radio_clm_hash"
	fi
} > "$build_identity.tmp"
mv "$build_identity.tmp" "$build_identity"
