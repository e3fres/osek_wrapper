#!/usr/bin/env bash
# Build an ESP-IDF project for the ESP32-C3 and run it in Espressif QEMU.
#
#   qemu.sh test <project dir> [scenario...]
#                   for each scenario (OSEK_SCENARIO, see tools/idf.sh): build,
#                   run until "OSEK_TEST_RESULT: PASS|FAIL" (timeout:
#                   QEMU_TIMEOUT s, default 120). Exit 0 if all PASS.
#                   Without scenarios the project is run once as is.
#   qemu.sh run  <project dir> [scenario]   interactive serial console (Ctrl+A X quits)
#   qemu.sh gdb  <project dir> [scenario]   QEMU halted with a GDB server on :1234
#
# QEMU runs with -icount (deterministic virtual time), see docs/plan.md §7.1.
set -euo pipefail

mode="${1:?mode: test|run|gdb}"
dir="${2:?project dir}"
shift 2
[[ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]] || { echo "error: use bazel run //:qemu_test" >&2; exit 1; }
idf_sh="${BUILD_WORKSPACE_DIRECTORY}/tools/idf.sh"
icount="-icount shift=3,align=off,sleep=off"

build_dir() { # [scenario]
    echo "${BUILD_WORKSPACE_DIRECTORY}/${dir}/build_esp32c3${1:+_$1}"
}

# Runs one scenario (or the plain project) in QEMU. Returns 0 on PASS,
# 1 on FAIL, 2 without a result.
run_test() { # [scenario]
    local scenario="${1:-}"
    local log result="" exited=0 pid line i
    export OSEK_SCENARIO="${scenario}"
    echo "=== ${dir}${scenario:+ scenario ${scenario}}"
    "${idf_sh}" "${dir}" esp32c3 build >/dev/null

    log="$(build_dir "${scenario}")/qemu.log"
    : >"${log}"
    setsid "${idf_sh}" "${dir}" esp32c3 qemu --qemu-extra-args="${icount}" \
        </dev/null >"${log}" 2>&1 &
    pid=$!

    for ((i = 0; i < ${QEMU_TIMEOUT:-120} * 10; i++)); do
        if line=$(grep -a -m1 -E "OSEK_TEST_RESULT: (PASS|FAIL)" "${log}"); then
            result="${line##*: }"
            result="${result%$'\r'}" # serial output is CRLF
            sleep 0.2                # let the rest of the output arrive
            break
        fi
        kill -0 "${pid}" 2>/dev/null || { exited=1; break; }
        sleep 0.1
    done
    kill -- -"${pid}" 2>/dev/null || true
    wait "${pid}" 2>/dev/null || true

    # Show the application output (from the boot banner on).
    sed -n '/ESP-ROM\|Unity\|osek/,$p' "${log}" | tr -d '\r' | grep -av "^$" || cat "${log}"
    case "${result}" in
    PASS) echo "QEMU: PASS${scenario:+ (${scenario})}"; return 0 ;;
    FAIL) echo "QEMU: FAIL${scenario:+ (${scenario})}"; return 1 ;;
    esac
    if ((exited)); then
        echo "QEMU: exited without a result (log: ${log})"
    else
        echo "QEMU: no result within ${QEMU_TIMEOUT:-120}s (log: ${log})"
    fi
    return 2
}

case "${mode}" in
run | gdb)
    export OSEK_SCENARIO="${1:-}"
    "${idf_sh}" "${dir}" esp32c3 build >/dev/null
    if [[ "${mode}" == run ]]; then
        exec "${idf_sh}" "${dir}" esp32c3 qemu --qemu-extra-args="${icount}" monitor
    fi
    exec "${idf_sh}" "${dir}" esp32c3 qemu --gdb --qemu-extra-args="${icount}"
    ;;
test)
    status=0
    summary=()
    for scenario in "${@:-}"; do
        if run_test "${scenario}"; then
            summary+=("PASS ${scenario:-${dir}}")
        else
            rc=$?
            ((rc > status)) && status=${rc}
            summary+=("FAIL ${scenario:-${dir}}")
        fi
    done
    echo "=== QEMU summary"
    printf '  %s\n' "${summary[@]}"
    exit "${status}"
    ;;
*)
    echo "unknown mode: ${mode}" >&2
    exit 1
    ;;
esac
