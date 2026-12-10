# osek_freertos

The OSEK/VDX OS 2.2.3 API (conformance classes BCC1 and ECC1) on top of
ESP-IDF's FreeRTOS, as a reusable ESP-IDF component. Reference target is the
ESP32-C6; target tests also run on the ESP32-C3 in QEMU.

**Status:** phases 1, 2, 5 and 6 of [docs/plan.md](docs/plan.md) are done.
`StartOS`, `ShutdownOS`, `GetActiveApplicationMode`, hooks, application modes,
the compile-time configuration, task management (`ActivateTask`,
`TerminateTask`, `ChainTask`, `Schedule`, `GetTaskID`, `GetTaskState`,
preemptive and non-preemptive tasks), interrupts (the interrupt services,
category 2 ISRs with `ISR(name)`, call-level checks) and counters and alarms
(a FreeRTOS-tick system counter, software counters with `IncrementCounter`,
`ACTIVATETASK` and `ALARMCALLBACK` alarms, autostart alarms) work. Resources
(phase 3) and events (phase 4, which also brings `SETEVENT` alarms) come next.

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
| `bazel run //:rms_board_test` / `//:rms_qemu_test` | Rate monotonic demo (`rms_app`, 7 tasks, 1.25 ms tick ISR) on the C6 board / in QEMU |
| `bazel run //:rms_c6_flash` | Flash `rms_app` and watch its live statistics |

`test_app` runs one scenario per build, since each has its own OSEK
configuration: `startup` (phase 1), `tasks` (phase 2, the default),
`isr` (phase 5) and `alarms` (phase 6).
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

A category 2 ISR is defined with `ISR(name)`, which also generates the
handler `void OS_ISR_name(void *arg)`:

```c
ISR(ButtonIsr) { ActivateTask(Worker); }

gpio_isr_handler_add(BUTTON_GPIO, OS_ISR_ButtonIsr, NULL);
// or from a driver callback, e.g. gptimer on_alarm: OS_ISR_TickIsr(NULL);
```

Other interrupt handlers are category 1 and may only use the interrupt
services. Don't register the wrapper with `ESP_INTR_FLAG_IRAM`.

A cyclic alarm on the system counter (FreeRTOS tick, `CONFIG_FREERTOS_HZ`):

```c
#define OS_COUNTERS(X) X(SystemTimer, 0xFFFFFFFF, 1, 1, TICK)
#define OS_ALARMS(X) \
    X(AlarmLed, SystemTimer, ACTIVATETASK, Led, 0, OS_AUTOSTART(OSDEFAULTAPPMODE), 50, 50)
```

## Layout

```
components/osek/      the component (include/, src/, port/, Kconfig, osek.bzl)
tests/scenarios/      scenarios shared by host tests and test_app, configurations
tests/host/           host harness and FreeRTOSConfig.h
tests/compile_fail/   configurations that must not compile
test_app/             ESP-IDF test app (ESP32-C6 board, ESP32-C3 QEMU)
rms_app/              rate monotonic demo application
third_party/          BUILD files for FreeRTOS-Kernel and Unity
tools/                idf.sh, qemu.sh, board.sh, serial_result.py
docs/plan.md          design and phases
```
