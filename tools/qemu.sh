#!/usr/bin/env bash
# Build an ESP-IDF project for the ESP32-C3 and run it in Espressif QEMU.
#
#   qemu.sh test <project dir>   run until "OSEK_TEST_RESULT: PASS|FAIL",
#                                exit 0 on PASS (timeout: QEMU_TIMEOUT s, default 120)
#   qemu.sh run  <project dir>   interactive serial console (Ctrl+A X quits)
#   qemu.sh gdb  <project dir>   start QEMU halted with a GDB server on :1234
#
# QEMU runs with -icount (deterministic virtual time), see docs/plan.md §7.1.
set -euo pipefail

mode="${1:?mode: test|run|gdb}"
dir="${2:?project dir}"
[[ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]] || { echo "error: use bazel run //:qemu_test" >&2; exit 1; }
idf_sh="${BUILD_WORKSPACE_DIRECTORY}/tools/idf.sh"
icount="-icount shift=3,align=off,sleep=off"

"${idf_sh}" "${dir}" esp32c3 build >/dev/null

case "${mode}" in
run)
    exec "${idf_sh}" "${dir}" esp32c3 qemu --qemu-extra-args="${icount}" monitor
    ;;
gdb)
    exec "${idf_sh}" "${dir}" esp32c3 qemu --gdb --qemu-extra-args="${icount}"
    ;;
test)
    log="${BUILD_WORKSPACE_DIRECTORY}/${dir}/build_esp32c3/qemu.log"
    timeout_s="${QEMU_TIMEOUT:-120}"
    : >"${log}"
    setsid "${idf_sh}" "${dir}" esp32c3 qemu --qemu-extra-args="${icount}" \
        </dev/null >"${log}" 2>&1 &
    pid=$!
    trap 'kill -- -"${pid}" 2>/dev/null || true' EXIT

    result=""
    exited=0
    for ((i = 0; i < timeout_s * 10; i++)); do
        if line=$(grep -a -m1 -E "OSEK_TEST_RESULT: (PASS|FAIL)" "${log}"); then
            result="${line##*: }"
            result="${result%$'\r'}" # serial output is CRLF
            sleep 0.2 # let the rest of the output arrive
            break
        fi
        kill -0 "${pid}" 2>/dev/null || { exited=1; break; }
        sleep 0.1
    done

    # Show the application output (from the boot banner on).
    sed -n '/ESP-ROM\|Unity\|osek/,$p' "${log}" | tr -d '\r' | grep -av "^$" || cat "${log}"
    case "${result}" in
    PASS) echo "QEMU: PASS"; exit 0 ;;
    FAIL) echo "QEMU: FAIL"; exit 1 ;;
    *)
        if ((exited)); then
            echo "QEMU: exited without a result (log: ${log})"
        else
            echo "QEMU: no result within ${timeout_s}s (log: ${log})"
        fi
        exit 2
        ;;
    esac
    ;;
*)
    echo "unknown mode: ${mode}" >&2
    exit 1
    ;;
esac
