#!/usr/bin/env bash
# Run idf.py for one ESP-IDF project and chip in the source tree.
# Used by the `bazel run` targets in //:BUILD.bazel.
#
#   idf.sh <project dir> <chip> <idf.py args...>
#
# Each chip gets its own build directory and sdkconfig (<project>/build_<chip>),
# so building for QEMU (esp32c3) never touches the ESP32-C6 configuration.
#
# OSEK_SCENARIO=<name> (test_app only) selects the test scenario; it is passed
# to CMake and gets its own build directory, <project>/build_<chip>_<name>.
set -euo pipefail

if [[ -z "${BUILD_WORKSPACE_DIRECTORY:-}" ]]; then
    echo "error: use 'bazel run', e.g. bazel run //:test_app_c6_build" >&2
    exit 1
fi
[[ $# -ge 2 ]] || { echo "usage: idf.sh <project dir> <chip> <idf.py args...>" >&2; exit 1; }

project="${BUILD_WORKSPACE_DIRECTORY}/$1"
chip="$2"
shift 2

if ! command -v idf.py >/dev/null 2>&1; then
    export IDF_PATH="${IDF_PATH:-$(cd "${BUILD_WORKSPACE_DIRECTORY}/../esp-idf" 2>/dev/null && pwd || echo "$HOME/projects/esp32/esp-idf")}"
    [[ -f "${IDF_PATH}/export.sh" ]] || { echo "error: ESP-IDF not found at ${IDF_PATH}; set IDF_PATH" >&2; exit 1; }
    # shellcheck disable=SC1091
    . "${IDF_PATH}/export.sh" >/dev/null
fi

# ESP-IDF only exports tools for the chips it was installed for (here: esp32c6),
# so QEMU (registered for esp32c3) is installed but not on PATH. Add it.
if ! command -v qemu-system-riscv32 >/dev/null 2>&1; then
    for qemu_bin in "${IDF_TOOLS_PATH:-$HOME/.espressif}"/tools/qemu-riscv32/*/qemu/bin; do
        [[ -x "${qemu_bin}/qemu-system-riscv32" ]] && PATH="${qemu_bin}:${PATH}"
    done
    export PATH
fi

build="${project}/build_${chip}"
idf=(idf.py -C "${project}")
if [[ -n "${OSEK_SCENARIO:-}" ]]; then
    build="${build}_${OSEK_SCENARIO}"
    idf+=(-D "OSEK_SCENARIO=${OSEK_SCENARIO}")
fi
idf+=(-B "${build}" -D "SDKCONFIG=${build}/sdkconfig")

# First use of this build directory: select the chip.
if [[ ! -f "${build}/sdkconfig" ]] || ! grep -q "^CONFIG_IDF_TARGET=\"${chip}\"" "${build}/sdkconfig"; then
    "${idf[@]}" set-target "${chip}"
fi

exec "${idf[@]}" "$@"
