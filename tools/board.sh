#!/usr/bin/env bash
# Flash an ESP-IDF project to the ESP32-C6 board and collect the test result.
#
#   board.sh test <project dir> [scenario...]
#
# For each scenario (OSEK_SCENARIO, see tools/idf.sh): build, flash, reset the
# board and read the serial output until "OSEK_TEST_RESULT: PASS|FAIL"
# (timeout: BOARD_TIMEOUT s, default 60). Exit 0 if all PASS.
# Port: ESPPORT (default /dev/ttyACM0).
set -euo pipefail

mode="${1:?mode: test}"
dir="${2:?project dir}"
shift 2
[[ "${mode}" == test ]] || { echo "unknown mode: ${mode}" >&2; exit 1; }
[[ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]] || { echo "error: use bazel run //:board_test" >&2; exit 1; }
idf_sh="${BUILD_WORKSPACE_DIRECTORY}/tools/idf.sh"
export ESPPORT="${ESPPORT:-/dev/ttyACM0}"
[[ -e "${ESPPORT}" ]] || { echo "error: no board at ${ESPPORT} (set ESPPORT)" >&2; exit 2; }

python=""
for p in "${IDF_TOOLS_PATH:-$HOME/.espressif}"/python_env/idf*_env/bin/python; do
    [[ -x "${p}" ]] && python="${p}"
done
[[ -n "${python}" ]] || { echo "error: ESP-IDF Python environment not found" >&2; exit 1; }

status=0
summary=()
for scenario in "${@:-}"; do
    export OSEK_SCENARIO="${scenario}"
    echo "=== ${dir}${scenario:+ scenario ${scenario}} on ${ESPPORT}"
    build="${BUILD_WORKSPACE_DIRECTORY}/${dir}/build_esp32c6${scenario:+_${scenario}}"
    if ! flash_out=$("${idf_sh}" "${dir}" esp32c6 -p "${ESPPORT}" flash 2>&1); then
        echo "${flash_out}" | tail -20
        echo "BOARD: flash failed${scenario:+ (${scenario})}"
        summary+=("FAIL ${scenario:-${dir}} (flash)")
        status=2
        continue
    fi
    rc=0
    "${python}" "${BUILD_WORKSPACE_DIRECTORY}/tools/serial_result.py" "${ESPPORT}" \
        "${BOARD_TIMEOUT:-60}" "${build}/board.log" || rc=$?
    if ((rc == 0)); then
        echo "BOARD: PASS${scenario:+ (${scenario})}"
        summary+=("PASS ${scenario:-${dir}}")
    else
        echo "BOARD: FAIL${scenario:+ (${scenario})}"
        summary+=("FAIL ${scenario:-${dir}}")
        ((rc > status)) && status=${rc}
    fi
done
echo "=== Board summary"
printf '  %s\n' "${summary[@]}"
exit "${status}"
