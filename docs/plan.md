# Plan: OSEK/VDX OS API on top of FreeRTOS (ESP-IDF, ESP32-C6)

Status: **approved** (2026-11-27). Implementation starts at phase 1.

Project: `~/projects/esp32/osek_freertos` (standalone; not part of any application).

**Decisions so far**

| Topic | Decision |
|-------|----------|
| Direction | OSEK API **on top of** FreeRTOS |
| Conformance classes | **BCC1 and ECC1** |
| Standard | **OSEK/VDX OS 2.2.3** naming and semantics (not AUTOSAR OS) |
| Configuration | **Compile-time X-macros in C**; OIL generator only as an optional later phase |
| Example | `examples/blink_osek` |
| Emulation | **QEMU** (Espressif fork, machine `esp32c3`) for target tests without hardware; the ESP32-C6 board stays the reference target |
| Project | Standalone repository, Bazel for host tests, `idf.py` for target builds |

## 1. Goal and scope

Provide the **OSEK/VDX OS 2.2.3** API, so OSEK-style application code
(`TASK(x)`, `ActivateTask`, `WaitEvent`, `GetResource`, alarms…) runs
unchanged on ESP-IDF's FreeRTOS. WiFi, lwIP, esp_timer and the other ESP-IDF
services keep running as normal FreeRTOS tasks next to it.

**In scope**
- Conformance classes **BCC1** (basic tasks) and **ECC1** (basic + extended tasks)
  - each task can be activated **once** (no queued activations)
  - **one task per priority**
- Tasks: basic and extended, preemptive and non-preemptive
- Events for extended tasks (32 per task; ECC1 requires at least 8)
- Resources: immediate priority ceiling, `RES_SCHEDULER`
- Counters and alarms (activate task, set event, callback; one-shot and cyclic)
- Interrupt API and category 2 ISRs
- Hook routines, standard and extended error status, `OSError*` macros
- Application modes, `StartOS` / `ShutdownOS`
- Static (compile-time) configuration
- Host and on-target tests

**Out of scope (v1)**
- **BCC2 / ECC2**: multiple activation and several tasks per priority.
  The design keeps that upgrade possible; see §3.8.
- AUTOSAR OS extensions (schedule tables, memory protection, timing protection, OS-Applications)
- OSEK COM / NM
- Multi-core: the ESP32-C6 is single-core HP. Dual-core chips would pin everything to one core.
- Hard real-time guarantees beyond what FreeRTOS gives
- Emulating WiFi, RMT/WS2812 or the ESP32-C6 itself (QEMU doesn't support them, see §7.1)

**Direction:** OSEK API *on top of* FreeRTOS. The reverse, the FreeRTOS API
on an OSEK kernel, is not planned.

## 2. Architecture

```
 ┌───────────────────────────────────────────────────────────┐
 │ OSEK application: TASK(..), ISR(..), ALARMCALLBACK(..)     │
 ├───────────────────────────────────────────────────────────┤
 │ osek/  public API  (os.h)                                 │
 │   task.c  event.c  resource.c  alarm.c  interrupt.c       │
 │   hooks.c  error.c  startup.c                              │
 │   ── OS-owned control blocks (TCB, RCB, ACB, counters) ── │
 ├───────────────────────────────────────────────────────────┤
 │ port/  FreeRTOS adapter  (only place that calls FreeRTOS) │
 ├───────────────────────────────────────────────────────────┤
 │ ESP-IDF FreeRTOS  ·  WiFi / lwIP / esp_timer tasks        │
 └───────────────────────────────────────────────────────────┘
```

Principles:
- **The OSEK state lives in OSEK structures**, protected by one critical
  section (`portENTER_CRITICAL` with the OS spinlock). FreeRTOS is only used to
  block, wake and prioritise threads, so OSEK semantics never depend on
  FreeRTOS object behaviour.
- **Static allocation only** (`xTaskCreateStatic`, static stacks), sized from
  the configuration. No heap use after `StartOS`.
- **A thin port layer** (`port/os_port_freertos.c`) lets the OSEK core run
  against the FreeRTOS POSIX port in host tests.

## 3. Mapping OSEK concepts to FreeRTOS

### 3.1 Priorities

With BCC1/ECC1 every task has its own priority, so OSEK tasks never share
a priority level. One case still needs care. ESP-IDF builds FreeRTOS with
`configUSE_TIME_SLICING = 1`, which can't be changed. A task holding a
resource runs at the resource's ceiling, which equals the priority of the
highest-priority task using it. If both had the same FreeRTOS priority,
time slicing would let that other task run while the resource is held.

**Solution: even FreeRTOS priorities for tasks, odd ones for ceilings.**

| OSEK situation | FreeRTOS priority |
|----------------|-------------------|
| Task with OSEK priority `p` (ready, running or about to wait) | `BASE + 2p` |
| Task holding a resource with ceiling `c` | `BASE + 2c + 1` |
| Non-preemptive task while running | `RES_SCHEDULER` ceiling (`BASE + 2·max + 1`) |

The resource holder sits strictly above every task up to the ceiling, so none
of them can run, time slicing included. Tasks above the ceiling still preempt.

**Priority band:** WiFi (23), esp_timer (22), event loop (20) and lwIP (18)
must stay above every OSEK task, or networking stalls. Default band is
FreeRTOS **2…17**, which gives **8 OSEK priorities (0–7)**. In BCC1/ECC1 that
also means **at most 8 OSEK tasks**. The band is configurable via Kconfig
`OSEK_PRIO_BASE` / `OSEK_PRIO_LEVELS`. The configuration check rejects
configurations that don't fit or that give two tasks the same priority.

### 3.2 Tasks

Every OSEK task is a static FreeRTOS task running a **runner loop**
(`src/task.c`):

```c
static void runner(void *arg) {
    for (;;) {
        os_port_wait_activation();        /* notification index 0 */
        critical { state = RUNNING; if NON: raise to OS_PRIO_SCHEDULER }
        PreTaskHook();
        if (setjmp(t->exit_ctx) == 0) {
            entry();                      /* TASK(x) body */
            ErrorHook(E_OS_SYS_MISSINGEND); /* extended: returned without TerminateTask */
        }
        PostTaskHook();
        task_finish(id);                  /* SUSPENDED, prio reset, wake ChainTask successor */
    }
}
```

**Locking rule.** OSEK state is only changed inside a short critical section,
and nothing in there can switch tasks. FreeRTOS calls that may switch
(notify, lowering a priority) come after it, between `vTaskSuspendAll` /
`xTaskResumeAll` when several must take effect together. Reason: on the
FreeRTOS POSIX port a yield inside a critical section switches threads
immediately (the nesting count is per thread), while ESP-IDF defers it to
the end of the critical section. With this rule both ports behave the same.

| Service | Implementation |
|---------|----------------|
| `TASK(x)` | `void OS_TASK_x(void)`. The body runs inside the runner. |
| `ActivateTask(t)` | Critical section: if `t` isn't `SUSPENDED`, `E_OS_LIMIT` (BCC1/ECC1: one activation), otherwise `READY`. Then notify index 0 (`FromISR` + `portYIELD_FROM_ISR` in an ISR). A higher-priority task preempts inside the notify. |
| `TerminateTask()` | Checks: task level (`E_OS_CALLEVEL`, always checked since `longjmp` needs a task), no resources held (`E_OS_RESOURCE`). Then `longjmp(t->exit_ctx)`. |
| `ChainTask(t)` | Critical section: check `t` (`E_OS_LIMIT`), mark it `READY` and record it as the successor. Then terminate. The successor is only **notified in `task_finish`**, after the caller is `SUSPENDED` and its priority reset, under the scheduler lock. A higher-priority successor therefore never sees its predecessor still running. Chaining to itself is one new activation of the same task. |
| `Schedule()` | Non-preemptive caller: drop to `BASE + 2p` (lowering the own priority yields to every higher-priority ready task), then raise back to `OS_PRIO_SCHEDULER`. Preemptive caller: no-op (`E_OK`). |
| `GetTaskID` | The OSEK task on the calling thread (the interrupted one in an ISR), `INVALID_TASK` otherwise. |
| `GetTaskState` | From the TCB. A task stored as `RUNNING` whose thread isn't the caller's is reported `READY`: it has been preempted. No context-switch hook is needed for this. |
| Autostart | `StartOS` activates all autostart tasks under the scheduler lock, so the highest-priority one runs first. |

**Extension:** `ActivateTask` may also be called from plain FreeRTOS tasks
(e.g. an ESP-IDF event handler), not only from OSEK tasks and ISRs.
`TerminateTask`, `ChainTask` and `Schedule` return `E_OS_CALLEVEL` there.

**Open for phase 7:** `os_state.level` is global. It is fine for the
`StartOS`/`ShutdownOS` phases, but the "inside ErrorHook" and hook call
levels need to be tracked per context (task or ISR), or an error in a task
that preempts another task's `ErrorHook` is not reported. Call-level checks
inside Pre/PostTaskHook are not enforced yet.

`longjmp` is safe here: it stays within the same task's stack and is only
used from task level outside any critical section. This is checked in extended
status.

**Deviation:** every OSEK task has its own stack. OSEK basic tasks would
normally share one. That costs RAM (e.g. 8 tasks × 3 KB = 24 KB of the C6's
512 KB). Stack sizes are set per task in the configuration.

### 3.3 Events (ECC1)

- Only extended tasks own events. Calling the event services for a basic task
  returns `E_OS_ACCESS` (extended status).
- The TCB holds `events_set` and `events_wait` (32-bit `EventMaskType`).
- `SetEvent`: in a critical section, OR in the bits. If the task is `WAITING`
  and `set & wait`, set it to `READY` and notify **index 1**.
- `WaitEvent(mask)`: if none of the bits is set, set `WAITING` and block on
  notification index 1. A non-preemptive task drops to `BASE + 2p` while waiting.
  Not allowed while holding a resource (`E_OS_RESOURCE`).
- `ClearEvent` / `GetEvent`: TCB only.
- Requires `CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES=2` (index 0 =
  activation, index 1 = event wakeup). No event groups are used, so there's no
  24-bit limit and no timer daemon dependency for ISR use.

### 3.4 Resources

- Immediate priority ceiling: `GetResource` raises the FreeRTOS priority to
  `BASE + 2·ceiling + 1` and pushes the resource on the task's LIFO stack.
  `ReleaseResource` pops it (wrong order → `E_OS_NOFUNC`) and restores the
  previous priority.
- `RES_SCHEDULER` has a ceiling at the top of the OSEK band.
- Ceilings are computed at configuration time from which tasks/ISRs use each
  resource.
- Resources used by ISRs (OSEK 2.2 optional feature) map to
  `portENTER_CRITICAL`. Planned for a later phase.

### 3.5 Counters and alarms

Implemented in `src/alarm.c` (phase 6).

- Counters are configured with `OS_COUNTERS` (§4). Type `TICK`: driven by
  the FreeRTOS tick, at most one, the system counter (`OSMAXALLOWEDVALUE`,
  `OSTICKSPERBASE`, `OSMINCYCLE`, `OSTICKDURATION`). Type `SOFT`: advanced
  by `IncrementCounter()` (extension, AUTOSAR name; task and category 2 ISR
  level). Every counter gets `OSMAXALLOWEDVALUE_<name>` etc.
- The TICK counter runs in the FreeRTOS tick hook:
  `esp_register_freertos_tick_hook_for_cpu(…, 0)` on ESP-IDF, so it ticks at
  `CONFIG_FREERTOS_HZ` (default 100 Hz). The processing runs as a category
  2 ISR (the same enter/exit as `ISR(x)`). On the host it is
  `vApplicationTickHook` in the POSIX port's tick signal handler; a task
  woken there gets the `FromISR` notify, and the switch happens when the
  tick returns. Counting is gated by `os_state.running`, so `ShutdownOS`
  stops all alarms.
- Each counter has a delta list of armed alarms, sorted by expiry; equal
  expiries stay in the order they were set. A tick decrements the head only.
  Expired alarms are unlinked (cyclic ones re-inserted) in the critical
  section; their actions run after it. Deltas are 64-bit, so a full wrap of
  a 32-bit counter (`SetAbsAlarm` to the current value) fits.
- Actions: `ActivateTask` (an active task gives `E_OS_LIMIT`, reported to
  `ErrorHook` by `ActivateTask`: the normal BCC1 overrun) or
  `ALARMCALLBACK(x)`, called at the counter's interrupt level with call
  level `OS_LEVEL_ALARMCALLBACK`. `SETEVENT` comes with events (phase 4);
  until then a configuration using it fails to compile.
- `IncrementCounter` at task level holds the scheduler lock while the
  expired actions run, so every action runs before any task they
  activate, as when the counter is driven from an ISR.
- Services: `SetRelAlarm`, `SetAbsAlarm`, `CancelAlarm`, `GetAlarm`,
  `GetAlarmBase`, `IncrementCounter`. `E_OS_STATE` and `E_OS_NOFUNC` in
  both statuses; `E_OS_ID`, `E_OS_VALUE` and `E_OS_CALLEVEL` (before
  StartOS, category 1 ISR, alarm callback) in extended status.
- **Deviation:** `SetRelAlarm` with increment 0 returns `E_OS_VALUE`, as in
  AUTOSAR; OSEK 2.2.3 leaves it open.
- `StartOS` activates the autostart tasks and sets the autostart alarms
  (`SetRelAlarm(alarm, alarmtime, cycletime)`) under one scheduler lock, so
  no task runs before the alarms are set.
- Optional later: a hardware counter on `gptimer` for sub-tick resolution.

**Host tick timing:** the POSIX port's tick isn't real time. On this
machine 50 ticks took 0.6 to 21 s, with or without the OSEK tick hook. Host
tests check behaviour and counter values. Checks against the FreeRTOS tick
(task start within the expiry tick, period ±1 tick) are exact on the
target only.

### 3.6 Interrupts

Implemented in `src/interrupt.c` (phase 5).

| Service | Implementation |
|---------|----------------|
| `DisableAllInterrupts` / `EnableAllInterrupts` | `portSET_INTERRUPT_MASK_FROM_ISR` / `portCLEAR_INTERRUPT_MASK_FROM_ISR` (raises the interrupt threshold; task and ISR context). No nesting. |
| `SuspendAllInterrupts` / `ResumeAllInterrupts` | Nesting counter; the outermost pair masks/restores as above |
| `SuspendOSInterrupts` / `ResumeOSInterrupts` | Nesting counter; the outermost pair is `portENTER_CRITICAL_SAFE` / `portEXIT_CRITICAL_SAFE` |
| `ISR(x)` (category 2) | Defines the body and a wrapper `void OS_ISR_x(void *arg)`. The wrapper counts the ISR nesting and sets the call level to ISR2. Register the wrapper with `esp_intr_alloc` / `gpio_isr_handler_add`, or call it from a driver callback (gptimer `on_alarm`). `ActivateTask` from an ISR calls `portYIELD_FROM_ISR`; the switch happens when the outermost interrupt returns. |
| Category 1 ISRs | Any other interrupt handler. Only the interrupt services are allowed there. |

Every interrupt that can use FreeRTOS sits below the critical-section
threshold, so "all" and "OS" interrupts are the same set on ESP-IDF.
Interrupts above it (which can't call FreeRTOS anyway) stay enabled.
Unmatched Resume/Enable calls are ignored. The interrupt state is global:
a context with interrupts masked can't be preempted, and a category 2 ISR
only runs while they are unmasked.

**Call levels (extended status):**
- A service other than the interrupt services, called from an ISR that
  isn't category 2, returns `E_OS_CALLEVEL`. Category 1 means "in ISR
  context with no category 2 ISR active", so a category 1 ISR nested in a
  category 2 ISR isn't detected.
- `TerminateTask`, `ChainTask` and `Schedule` return `E_OS_CALLEVEL` from
  any ISR (already in phase 2).
- Implementation specific: services that can reschedule (`ActivateTask`,
  `TerminateTask`, `ChainTask`, `Schedule`) return `E_OS_SYS_DISABLEDINT`
  while the caller has interrupts disabled or suspended (like AUTOSAR's
  `E_OS_DISABLEDINT`). Reads such as `GetTaskID` stay allowed.
- A task or category 2 ISR that ends with interrupts still masked gets
  them unmasked, and `E_OS_SYS_DISABLEDINT` is reported
  (`OSServiceId_TerminateTask` or `OSServiceId_ISR`). The unmask happens in
  standard status too; otherwise nothing else could run.

**Host tests:** the POSIX port has no interrupts. A test raises one by
calling the ISR wrapper from a task; `os_port_isr_enter/exit` make
`os_port_in_isr()` true and lock the scheduler, so a task woken by the ISR
runs when it returns, as after a real interrupt. Masking is a critical
section there. Tests that need real masking or a GPIO run on the target
only.

### 3.7 Startup, shutdown, hooks, errors

- `StartOS(mode)`: called from `app_main` after ESP-IDF init (NVS, WiFi
  etc.). Creates all OSEK tasks suspended, then calls `StartupHook`.
  Auto-start tasks and alarms for `mode` are activated, and `app_main`'s task
  is deleted. Does not return.
- **Deviation:** `StartupHook` runs with interrupts enabled. Masking them would
  break `printf`/logging in the hook on ESP-IDF. No OSEK task can run during
  the hook, because tasks are only activated after it returns.
- `ShutdownOS(err)`: `ShutdownHook(err)`, stops alarms, suspends OSEK tasks,
  then parks. Kconfig option to `esp_restart()` instead.
- Hooks are weak symbols with empty defaults (`src/hooks.c`): `ErrorHook`,
  `PreTaskHook`, `PostTaskHook`, `StartupHook`, `ShutdownHook`. Defining one in
  the application enables it; no configuration switch is needed.
- **Deviation:** Pre/PostTaskHook run at activation start/end and around
  `WaitEvent`, not on every preemption. Exact per-switch hooks would need
  FreeRTOS trace macros (`traceTASK_SWITCHED_IN`), which ESP-IDF doesn't expose
  cleanly. Possible later improvement.
- Standard vs extended status via Kconfig `OSEK_STATUS_EXTENDED`. Extended
  checks IDs, call level, resource order and missing `TerminateTask`.
  `OSErrorGetServiceId()` and the parameter macros are kept in a per-call
  record for `ErrorHook`.

### 3.8 Upgrade path to BCC2/ECC2 (not in v1)

To add BCC2/ECC2 later:
- Replace the `SUSPENDED` check in `ActivateTask` with an activation counter.
- Add a "running boost" at `BASE + 2p + 1`, so a running task sits above its
  same-priority peers. Time slicing can't rotate to them, and waiting peers
  keep FIFO order. The even/odd band already leaves room for it.

The v1 data structures reserve the counter field, so the upgrade doesn't
change the public API.

## 4. Configuration

**X-macro configuration in C** (`osek_cfg.h` in the application):

```c
/*          name      prio  type      sched  stack  autostart */
#define OS_TASKS(X) \
    X(Fetch,     2,    EXTENDED, FULL,  6144,  OSDEFAULTAPPMODE) \
    X(Led,       5,    BASIC,    FULL,  2048,  0) \
    X(Log,       1,    BASIC,    NON,   3072,  0)

#define OS_RESOURCES(X)  X(ScheduleData, Fetch, Led)   /* users -> ceiling */
#define OS_EVENTS(X)     X(EvWifiUp, Fetch) X(EvRefresh, Fetch)
/*          name         max         ticksperbase  mincycle  type */
#define OS_COUNTERS(X)   X(SystemTimer, 0xFFFFFFFF, 1,            1,        TICK)
/*          name      counter      action        target  event  autostart                       alarmtime cycletime */
#define OS_ALARMS(X)     X(AlarmLed, SystemTimer, ACTIVATETASK, Led,    0,     OS_AUTOSTART(OSDEFAULTAPPMODE), 50,       50)
```

The X-macros generate IDs, control-block tables, static stacks, resource
ceilings and compile-time `_Static_assert` checks:
- unique task priorities (BCC1/ECC1)
- priorities fit the band
- events only on extended tasks
- ID ranges

There is no activation column: each task has exactly one activation.

**Later (optional): OIL generator.** `tools/oil2c.py` turns a standard
`.oil` file into `osek_cfg.h`, rejecting `ACTIVATION > 1` and shared
priorities. It hooks into the ESP-IDF CMake build (`add_custom_command`) and
Bazel (`genrule`), and gets its own pytest tests.

## 5. Code layout

A standalone project at `~/projects/esp32/osek_freertos`, with its own git
repository. Bazel builds and runs the host tests; `idf.py` builds for the
target. The OSEK layer is a reusable ESP-IDF component. Applications use it
through `EXTRA_COMPONENT_DIRS`, or later through `idf_component.yml`
(`override_path`).

```
osek_freertos/
├── MODULE.bazel  .bazelrc  .bazelversion  BUILD.bazel
├── README.md
├── docs/plan.md                 this file
├── components/osek/             the ESP-IDF component
│   ├── CMakeLists.txt  Kconfig  idf_component.yml  BUILD.bazel
│   ├── include/os.h             public OSEK API, types, status codes
│   ├── include/os_cfg_gen.h     X-macro expansion of the app's osek_cfg.h
│   ├── src/task.c event.c resource.c alarm.c counter.c interrupt.c
│   │       startup.c hooks.c error.c
│   ├── port/os_port.h           port interface
│   ├── port/os_port_freertos.c  FreeRTOS / ESP-IDF implementation
│   └── test/                    on-target Unity tests
├── test_app/                    idf.py project running the target tests (esp32c6 board, esp32c3 QEMU)
│   └── sdkconfig.defaults.esp32c3 / .esp32c6
├── examples/blink_osek/         minimal ESP-IDF app: alarm-driven LED task, event wait
│                                (LED backend RGB / GPIO / LOG for QEMU)
├── tests/                       host tests (Bazel, FreeRTOS POSIX port)
├── third_party/                 BUILD files for FreeRTOS-Kernel and Unity
└── tools/
    ├── idf.sh                   idf.py wrapper for `bazel run` targets
    ├── qemu.sh                  build + run in QEMU, Unity result as exit code
    └── oil2c.py                 phase 8 (optional)
```

## 6. Implementation phases

Each phase ends with passing tests and a commit. From phase 1 on, "passing" means host tests **and** `//:qemu_test`, plus `//:board_test` on the C6 board when one is connected.

| Phase | Content | Exit criteria |
|-------|---------|---------------|
| 0 | Review this plan, settle the open questions (§9) | ✅ Done 2026-11-27 |
| 1 | ✅ **Done: host, QEMU (2026-11-27), ESP32-C6 board (2026-11-29).** Skeleton: types, status codes, X-macro config with compile-time checks, port layer, `StartOS`/`ShutdownOS`, `StartupHook`/`ShutdownHook`, app modes. **QEMU setup:** install `qemu-riscv32`, `test_app` for esp32c3, `tools/qemu.sh`, `//:qemu_test` | Empty config boots on C6 **and in QEMU**; host build; `bazel run //:qemu_test` passes |
| 2 | ✅ **Done: host, QEMU, ESP32-C6 board (2026-11-29).** **BCC1 tasks**: `ActivateTask` (single activation, `E_OS_LIMIT`), `TerminateTask`, `ChainTask`, `Schedule`, `GetTaskID`, `GetTaskState`, preemptive and non-preemptive, priority mapping | Preemption and ordering tests pass |
| 3 | **Resources** (deferred, done after phase 5): ceiling protocol on odd priorities, `RES_SCHEDULER`, LIFO checks | Priority-inversion and time-slicing tests |
| 4 | **ECC1** (deferred, done after phase 5): extended tasks, events, `WAITING` state | Event wait/set tests from task and ISR |
| 5 | ✅ **Done: host, QEMU, ESP32-C6 board (2026-12-10).** **Interrupts**: interrupt API, `ISR(x)` category 2 wrapper, call-level checks | gptimer ISR activates task in QEMU and on C6; GPIO ISR on C6 |
| 6 | ✅ **Done: host, QEMU, ESP32-C6 board (2026-12-10).** **Counters/alarms**: tick-driven `SystemTimer`, software counters, all alarm actions | Tick counts exact in QEMU (`-icount`); period accuracy ±1 tick on C6; overrun → `E_OS_LIMIT` |
| 7 | **Error handling**: extended status for every service, `ErrorHook`, `OSError*` macros | Every service's error codes tested |
| 8 | Optional **OIL generator** | `.oil` → identical tables |
| 9 | **Example** `examples/blink_osek`: LED task activated by a cyclic alarm, an extended task waiting for an ISR event, a resource shared between two tasks | Runs on ESP32-C6 and in QEMU (`bazel run //:qemu_example`, LOG backend), documented in README |

## 7. Test strategy

- **Host (Bazel):** OSEK core + port layer against the **FreeRTOS-Kernel POSIX
  port** (pinned `http_archive`, **V11.3.3**). V11.1.0 deadlocked in about 25% of
  runs in `vTaskEndScheduler`: deleting the idle task left its event mutex
  owned by a cancelled thread. That is fixed upstream (robust mutexes, reworked
  `vPortEndScheduler`). Scenario tests record an
  execution trace (`"A start, B preempts, B end, A end"`) and compare it with
  the expected OSEK order. The POSIX port uses signals, which conflict with
  ASan, so these targets build with `--config=nosan`.
- **Emulator (QEMU, ESP32-C3):** the same Unity test app and the example, run
  in QEMU without hardware. See §7.1.
- **Target (ESP32-C6):** Unity test app in `test_app/`. Covers real
  interrupts, tick accuracy, and coexistence with WiFi (OSEK load must not
  starve lwIP).
- **Conformance:** organise the tests along the OSEK/VDX OS test plan, using
  only the **BCC1 and ECC1** test cases, so coverage can be shown per class.
- **BCC1/ECC1-specific cases:**
  - `ActivateTask` on a non-suspended task → `E_OS_LIMIT`
  - `ChainTask` to self
  - a resource holder can't be time-sliced against the task at the ceiling priority
  - config with duplicate priorities or events on basic tasks fails to compile

### 7.1 QEMU emulation

**Why the ESP32-C3:** Espressif's QEMU (`qemu-riscv32`, `esp_develop_9.2.2`
for ESP-IDF v6.0) emulates the ESP32, ESP32-S3 and ESP32-C3, but not the
ESP32-C6. The C3 is the closest match:
- single-core RISC-V
- the same ESP-IDF FreeRTOS port
- the same `esp_intr_alloc`, systimer tick and gptimer APIs

The OSEK layer only uses ESP-IDF APIs, never registers directly, so the same
code builds for both chips.

**Three test tiers:**

| Tier | Runs on | What it proves |
|------|---------|----------------|
| Host | Linux, FreeRTOS POSIX port (Bazel) | OSEK semantics, scheduling traces, error codes. Fast and on every change. |
| **Emulator** | **QEMU `esp32c3`** | Real ESP-IDF FreeRTOS port, real interrupt path (ISR cat 2, `FromISR`, `portYIELD_FROM_ISR`), tick-hook alarms, `StartOS` from `app_main`, stack sizes, boot. No hardware needed. |
| Hardware | ESP32-C6 board | The actual chip, WiFi coexistence, LED, real-time accuracy |

**What can't be emulated, and the workaround:**

| Feature | In QEMU | Workaround |
|---------|---------|------------|
| WiFi / lwIP coexistence | Not emulated | Hardware tier only. QEMU has an `open_eth` Ethernet NIC if a network load test is wanted later. |
| RMT (WS2812 LED) | Not emulated | `blink_osek` gets an LED backend selected by Kconfig: `RGB` (C6), `GPIO`, or `LOG`, which prints LED on/off and is the QEMU default |
| GPIO input interrupts | No external stimulus | ISR tests use a **gptimer alarm interrupt** as the category 2 ISR source, which works in QEMU and on hardware. GPIO ISRs are tested on hardware only. |
| Real-time timing | Host-speed dependent | Run with `-icount` (deterministic virtual time) via `idf.py qemu --qemu-extra-args`. Timing assertions in QEMU check order and tick counts, not wall-clock µs. |
| ESP32-C6 specifics (interrupt matrix, LP core) | C3 differs | Kept out of the OSEK layer. Hardware tier covers them. |

**Build setup:**
- `test_app/` and `examples/blink_osek/` get `sdkconfig.defaults.esp32c3` (LED
  backend `LOG`, larger log buffer) next to `sdkconfig.defaults.esp32c6`.
- Separate build directories per chip:
  `idf.py -B build_qemu -D SDKCONFIG=sdkconfig.qemu set-target esp32c3`.
  Building for QEMU never touches the C6 `sdkconfig`.
- Bazel run targets (`tools/qemu.sh`):

  | Command | What it does |
  |---------|--------------|
  | `bazel run //:qemu_test` | Build `test_app` for esp32c3, run it in QEMU, return the Unity result as the exit code (timeout guarded) |
  | `bazel run //:qemu_example` | Run `blink_osek` in QEMU with the serial monitor |
  | `bazel run //:qemu_debug` | QEMU with a GDB server (`idf.py qemu gdb`) |
- **Automated result parsing:** the test app prints Unity's summary and
  `qemu.sh` exits with its status. `pytest-embedded` (`--embedded-services
  idf,qemu`) is an option later for richer assertions; it isn't installed in
  the ESP-IDF Python env today.

**One-time install (needs approval when we get there):**
`python $IDF_PATH/tools/idf_tools.py install qemu-riscv32`. This writes to
`~/.espressif`, outside the project. ESP-IDF on this machine doesn't have it yet.

## 8. Risks

| Risk | Mitigation |
|------|------------|
| At most 8 OSEK tasks/priorities in the default band | Configurable band. Document the trade-off against WiFi/lwIP priorities. |
| Time slicing between a resource holder and the task at the ceiling priority | Ceilings on odd priorities (§3.1), covered by host and target tests |
| Cyclic alarm overruns lose activations (BCC1 has no queueing) | `E_OS_LIMIT` reported to `ErrorHook`; documented; BCC2 upgrade path (§3.8) |
| `longjmp` out of a task body skips application cleanup | That matches OSEK semantics. Extended status forbids `TerminateTask` with resources held or inside a critical section. |
| Tick-hook alarms add ISR latency | Delta list, so only the head is checked per tick. Measure on target. |
| RAM: one stack per task | Per-task stack sizes. Use `uxTaskGetStackHighWaterMark` in a debug build to tune them. |
| Pre/PostTaskHook not called on every preemption | Documented deviation. Trace-macro option later. |
| ESP-IDF FreeRTOS differs from upstream (spinlocks, `xPortInIsrContext`) | Keep all of it in `port/`. The host port provides equivalents. |
| QEMU emulates the ESP32-C3, not the C6 | No chip-specific code in the OSEK layer. Every phase still ends with a hardware run on the C6. |
| QEMU timing isn't real time, so tests flake | `-icount` deterministic time. QEMU tests assert ordering and tick counts only. |
| QEMU gaps (WiFi, RMT, GPIO stimulus) | LED `LOG` backend, gptimer as the ISR source, WiFi tests on hardware only (§7.1) |

## 9. Resolved questions

| # | Question | Answer |
|---|----------|--------|
| 1 | Direction: OSEK API on top of FreeRTOS, or the reverse? | On top of FreeRTOS |
| 2 | Configuration: X-macros first, or an OIL generator from the start? | Compile-time X-macros |
| 3 | Example: is `blink_osek` enough as a demo? | Yes |
| 4 | OSEK/VDX OS 2.2.3 or AUTOSAR OS naming/semantics? | OSEK/VDX OS 2.2.3 |
| – | Conformance classes | BCC1 and ECC1 |
| – | Emulation | QEMU, machine `esp32c3` (no C6 support in QEMU) |
