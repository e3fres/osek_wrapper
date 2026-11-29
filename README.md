# osek_freertos

The OSEK/VDX OS 2.2.3 API (conformance classes BCC1 and ECC1) on top of
ESP-IDF's FreeRTOS, as a reusable ESP-IDF component. Reference target is the
ESP32-C6; target tests also run on the ESP32-C3 in QEMU.

**Status:** phase 2 (BCC1 tasks) of [docs/plan.md](docs/plan.md).
`StartOS`, `ShutdownOS`, `GetActiveApplicationMode`, hooks, application modes,
the compile-time configuration and task management (`ActivateTask`,
`TerminateTask`, `ChainTask`, `Schedule`, `GetTaskID`, `GetTaskState`,
preemptive and non-preemptive tasks) work. Resources come in phase 3.

## Requirements

- ESP-IDF v6.0 (`~/projects/esp32/esp-idf`, or set `IDF_PATH`)
- Bazel 8.4.2 via Bazelisk (`.bazelversion`)
- For QEMU: `python $IDF_PATH/tools/idf_tools.py install qemu-riscv32`, plus the
  system libraries `libsdl2-2.0-0` and `libslirp0`. ESP-IDF only puts tools on
  `PATH` for the chips it was installed for, so `tools/idf.sh` adds the
  installed QEMU itself when it is missing.

## Commands

| Command | What it does |
|---------|--------------|
| `bazel test //...` | Host tests: scenarios on the FreeRTOS POSIX port, plus compile-time config checks |
| `bazel run //:qemu_test` | Build every `test_app` scenario for the ESP32-C3, run each in QEMU, exit 0 if all PASS |
| `bazel run //:qemu_run [-- <scenario>]` | One scenario in QEMU with an interactive console |
| `bazel run //:qemu_debug [-- <scenario>]` | QEMU halted with a GDB server on `:1234` |
| `bazel run //:board_test` | Flash every `test_app` scenario to the C6 board (`ESPPORT`, default `/dev/ttyACM0`), read the result over serial, exit 0 if all PASS |
| `bazel run //:test_app_c6_build` | Build `test_app` for the ESP32-C6 |
| `bazel run //:test_app_c6_flash -- -p /dev/ttyACM0` | Flash and monitor the C6 board |

`test_app` runs one scenario per build, since each has its own OSEK
configuration: `startup` (phase 1) and `tasks` (phase 2, the default).
Select one with `OSEK_SCENARIO`, e.g.
`OSEK_SCENARIO=startup bazel run //:test_app_c6_flash -- -p /dev/ttyACM0`.
Each chip and scenario has its own build directory and `sdkconfig`
(`test_app/build_<chip>_<scenario>`, or `build_<chip>` without a scenario).

## Using the component

```cmake
# project CMakeLists.txt
set(EXTRA_COMPONENT_DIRS path/to/osek_freertos/components)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# optional, defaults to <project>/main:
idf_build_set_property(OSEK_CONFIG_DIR ${CMAKE_CURRENT_LIST_DIR}/main)
project(my_app)
```

The application provides `osek_cfg.h` (format in
`components/osek/include/os_cfg.h`) and calls `StartOS(OSDEFAULTAPPMODE)` from
`app_main`.

## Layout

```
components/osek/      the component (include/, src/, port/, Kconfig, osek.bzl)
tests/scenarios/      scenarios shared by host tests and test_app, configurations
tests/host/           host harness and FreeRTOSConfig.h
tests/compile_fail/   configurations that must not compile
test_app/             ESP-IDF test app (ESP32-C6 board, ESP32-C3 QEMU)
third_party/          BUILD files for FreeRTOS-Kernel and Unity
tools/                idf.sh, qemu.sh
docs/plan.md          design and phases
```
