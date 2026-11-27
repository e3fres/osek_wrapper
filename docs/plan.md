# Plan: OSEK/VDX OS API on top of FreeRTOS (ESP-IDF, ESP32-C6)

Status: **draft for review**. Nothing is implemented yet.

Project: `~/projects/esp32/osek_freertos` (standalone; not part of any application).

## 1. Goal and scope

Provide the **OSEK/VDX OS 2.2.3** API, so OSEK-style application code
(`TASK(x)`, `ActivateTask`, `WaitEvent`, `GetResource`, alarms…) runs
unchanged on ESP-IDF's FreeRTOS. WiFi, lwIP, esp_timer and the other ESP-IDF
services keep running as normal FreeRTOS tasks next to it.

**In scope**
- Conformance classes **BCC1, BCC2, ECC1, ECC2**
- Tasks (basic and extended, preemptive and non-preemptive), multiple activation
- Events, resources (immediate priority ceiling, `RES_SCHEDULER`)
- Counters and alarms (activate task, set event, callback; one-shot and cyclic)
- Interrupt API and category 2 ISRs
- Hook routines, standard and extended error status, `OSError*` macros
- Application modes, `StartOS` / `ShutdownOS`
- Static (compile-time) configuration
- Host and on-target tests

**Out of scope (v1)**
- AUTOSAR OS extensions (schedule tables, memory protection, timing protection, OS-Applications)
- OSEK COM / NM
- Multi-core: the ESP32-C6 is single-core HP. Dual-core chips would pin everything to one core.
- Hard real-time guarantees beyond what FreeRTOS gives

**Direction assumption:** OSEK API *on top of* FreeRTOS. The reverse, the
FreeRTOS API on an OSEK kernel, is not planned.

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

OSEK requires that tasks of the same priority never preempt each other and run
in activation (FIFO) order. ESP-IDF builds FreeRTOS with
`configUSE_TIME_SLICING = 1`, which can't be changed, so equal-priority tasks
would round-robin on every tick.

**Solution: two FreeRTOS priorities per OSEK priority.**

| OSEK state | FreeRTOS priority |
|------------|-------------------|
| Task with OSEK priority `p` is *ready* (queued) | `BASE + 2p` |
| Task with OSEK priority `p` is *running* | `BASE + 2p + 1` (boost) |
| Task holding a resource with ceiling `c` | `BASE + 2c + 1` |
| Non-preemptive task while running | Ceiling of `RES_SCHEDULER` |

- A running task sits one level above its ready peers, so time slicing can't
  rotate to them.
- Waiting peers queue at `BASE + 2p` in the order they became ready, which is
  FreeRTOS's FIFO insertion order. That gives OSEK FIFO order.
- On termination the task drops to `BASE + 2p` and calls `taskYIELD()`. A
  re-activated instance (BCC2) then goes behind its peers, as OSEK requires.

**Priority band:** WiFi (23), esp_timer (22), event loop (20) and lwIP (18)
must stay above every OSEK task, or networking stalls. Default band is
FreeRTOS **2…17**, which gives **8 OSEK priority levels** (0–7), configurable via
Kconfig `OSEK_PRIO_BASE` / `OSEK_PRIO_LEVELS`. The configuration check rejects
configurations that don't fit.

### 3.2 Tasks

Every OSEK task is a static FreeRTOS task running a **runner loop**:

```c
static void runner(void *arg) {
    os_tcb_t *t = arg;
    for (;;) {
        port_wait_activation(t);          /* notification index 0 */
        port_set_prio(t, RUNNING_PRIO(t));
        t->state = RUNNING;
        PreTaskHook();
        if (setjmp(t->exit_ctx) == 0) {
            t->entry();                   /* TASK(x) body */
            os_error(E_OS_MISSINGEND);    /* returned without TerminateTask */
        }
        PostTaskHook();
        os_task_finish(t);                /* activations--, state, prio drop, yield */
    }
}
```

| Service | Implementation |
|---------|----------------|
| `TASK(x)` | `void OS_TASK_x(void)`. The body runs inside the runner. |
| `ActivateTask(t)` | In a critical section: `activations++` (limit → `E_OS_LIMIT`). If suspended: `READY`, then notify index 0. From ISR: `vTaskNotifyGiveIndexedFromISR` + yield. |
| `TerminateTask()` | Checks: no resources held (`E_OS_RESOURCE`), not ISR level (`E_OS_CALLEVEL`). Clears events, then `longjmp(t->exit_ctx)`. |
| `ChainTask(t)` | Activate `t`, then terminate (one critical section, so no window). |
| `Schedule()` | Non-preemptive caller: drop to `BASE + 2p + 1`, `taskYIELD()`, raise back again. |
| `GetTaskID` / `GetTaskState` | Read from the TCB. |

`longjmp` is safe here: it stays within the same task's stack and is only
used from task level outside any critical section. This is checked in extended
status.

**Deviation:** every OSEK task has its own stack. OSEK basic tasks would
normally share one. That costs RAM (e.g. 8 tasks × 3 KB = 24 KB of the C6's
512 KB). Stack sizes are set per task in the configuration.

### 3.3 Events (ECC1/ECC2)

- The TCB holds `events_set` and `events_wait` (32-bit `EventMaskType`).
- `SetEvent`: in a critical section, OR in the bits. If the task is `WAITING`
  and `set & wait`, set it to `READY` and notify **index 1**.
- `WaitEvent(mask)`: if no bit is set, `WAITING`, drop priority to
  `BASE + 2p`, block on notification index 1. When woken, boost to running
  priority again.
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

- `SystemTimer` counter is driven by the FreeRTOS tick via
  `esp_register_freertos_tick_hook()`, so it ticks at `CONFIG_FREERTOS_HZ`
  (default 100 Hz). This runs in ISR context.
- Each counter has a sorted delta list of armed alarms. On each tick the head
  is checked and expired alarms run their action:
  `ActivateTask` / `SetEvent` through the ISR path, or `ALARMCALLBACK(x)`.
  Callbacks run in tick-ISR context, which matches OSEK.
- `SetRelAlarm`, `SetAbsAlarm`, `CancelAlarm`, `GetAlarm`, `GetAlarmBase`,
  `IncrementCounter` (software counters, from task or ISR).
- Optional later: a hardware counter on `gptimer` for sub-tick resolution.

### 3.6 Interrupts

| Service | Implementation |
|---------|----------------|
| `DisableAllInterrupts` / `EnableAllInterrupts` | `portDISABLE_INTERRUPTS` / `portENABLE_INTERRUPTS` (no nesting) |
| `SuspendAllInterrupts` / `ResumeAllInterrupts` | Nesting counter around the above |
| `SuspendOSInterrupts` / `ResumeOSInterrupts` | Nesting counter around `portENTER_CRITICAL` |
| `ISR(x)` (category 2) | `void OS_ISR_x(void *arg)`. A wrapper sets "ISR level", calls the body and yields at exit when needed (`portYIELD_FROM_ISR`). Registered with `esp_intr_alloc` / `gpio_isr_handler_add`. |
| Category 1 ISRs | Plain ESP-IDF ISRs. They must not call the OS API (checked in extended status). |

API functions detect ISR context with `xPortInIsrContext()` and use the
`FromISR` FreeRTOS calls. The OSEK "allowed in context" table is enforced in
extended status (`E_OS_CALLEVEL`).

### 3.7 Startup, shutdown, hooks, errors

- `StartOS(mode)`: called from `app_main` after ESP-IDF init (NVS, WiFi
  etc.). Creates all OSEK tasks suspended, then calls `StartupHook`
  with OS interrupts suspended. Auto-start tasks and alarms for `mode` are
  activated, and `app_main`'s task is deleted. Does not return.
- `ShutdownOS(err)`: `ShutdownHook(err)`, stops alarms, suspends OSEK tasks,
  then parks. Kconfig option to `esp_restart()` instead.
- Hooks are weak symbols, each enabled by configuration: `ErrorHook`,
  `PreTaskHook`, `PostTaskHook`, `StartupHook`, `ShutdownHook`.
- **Deviation:** Pre/PostTaskHook run at activation start/end and around
  `WaitEvent`, not on every preemption. Exact per-switch hooks would need
  FreeRTOS trace macros (`traceTASK_SWITCHED_IN`), which ESP-IDF doesn't expose
  cleanly. Possible later improvement.
- Standard vs extended status via Kconfig `OSEK_STATUS_EXTENDED`. Extended
  checks IDs, call level, resource order and missing `TerminateTask`.
  `OSErrorGetServiceId()` and the parameter macros are kept in a per-call
  record for `ErrorHook`.

## 4. Configuration

**Phase 1: X-macro configuration in C** (`osek_cfg.h` in the application):

```c
/*          name      prio  act  type      sched    stack  autostart */
#define OS_TASKS(X) \
    X(Fetch,     2,    1,  EXTENDED, FULL,    6144,  OSDEFAULTAPPMODE) \
    X(Led,       5,    1,  BASIC,    FULL,    2048,  0) \
    X(Log,       1,    4,  BASIC,    NON,     3072,  0)

#define OS_RESOURCES(X)  X(ScheduleData, Fetch, Led)   /* users -> ceiling */
#define OS_EVENTS(X)     X(EvWifiUp, Fetch) X(EvRefresh, Fetch)
#define OS_COUNTERS(X)   X(SystemTimer, 0xFFFFFFFF, 1, 1)
#define OS_ALARMS(X)     X(AlarmLed, SystemTimer, ACTIVATETASK, Led, 0)
```

The X-macros generate IDs, control-block tables, static stacks, resource
ceilings and `_Static_assert` sanity checks (band fit, ID ranges) at
compile time.

**Phase 2 (optional): OIL generator.** `tools/oil2c.py` turns a standard
`.oil` file into `osek_cfg.h`. It hooks into the ESP-IDF CMake build
(`add_custom_command`) and Bazel (`genrule`), and gets its own pytest tests.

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
├── test_app/                    idf.py project running the target tests (esp32c6)
├── examples/blink_osek/         minimal ESP-IDF app: alarm-driven LED task, event wait
├── tests/                       host tests (Bazel, FreeRTOS POSIX port)
├── third_party/                 BUILD files for FreeRTOS-Kernel and Unity
└── tools/
    ├── idf.sh                   idf.py wrapper for `bazel run` targets
    └── oil2c.py                 phase 9
```

## 6. Implementation phases

Each phase ends with passing tests and a commit.

| Phase | Content | Exit criteria |
|-------|---------|---------------|
| 0 | Review this plan, settle the open questions (§9) | Plan approved |
| 1 | Skeleton: types, status codes, X-macro config, port layer, `StartOS`/`ShutdownOS`, `StartupHook`/`ShutdownHook`, app modes | Empty config boots on C6; host build |
| 2 | **BCC1**: `ActivateTask`, `TerminateTask`, `ChainTask`, `Schedule`, `GetTaskID`, `GetTaskState`, preemptive and non-preemptive, priority boost scheme | Preemption/ordering tests pass |
| 3 | **BCC2**: multiple activation, several tasks per priority, FIFO | FIFO and activation-limit tests |
| 4 | **Resources**: ceiling protocol, `RES_SCHEDULER`, LIFO checks | Priority inversion test |
| 5 | **ECC1/ECC2**: events, `WAITING` state | Event wait/set tests from task and ISR |
| 6 | **Interrupts**: interrupt API, `ISR(x)` category 2 wrapper, call-level checks | GPIO ISR activates task on target |
| 7 | **Counters/alarms**: tick-driven `SystemTimer`, software counters, all alarm actions | Alarm period accuracy ±1 tick |
| 8 | **Error handling**: extended status for every service, `ErrorHook`, `OSError*` macros | Every service's error codes tested |
| 9 | Optional **OIL generator** | `.oil` → identical tables |
| 10 | **Example** `examples/blink_osek`: LED task activated by a cyclic alarm, an extended task waiting for a GPIO ISR event, a resource shared with WiFi-connected code | Runs on ESP32-C6, documented in README |
| 11 | Optional: let other apps (e.g. `thrash_schedule`) use the component | Separate decision, done in that project |

## 7. Test strategy

- **Host (Bazel):** OSEK core + port layer against the **FreeRTOS-Kernel POSIX
  port** (pinned `http_archive`, e.g. V11.1.0). Scenario tests record an
  execution trace (`"A start, B preempts, B end, A end"`) and compare it with
  the expected OSEK order. The POSIX port uses signals, which conflict with
  ASan, so these targets build with `--config=nosan`.
- **Target (ESP32-C6):** Unity test app under `components/osek/test`. Covers
  real interrupts, tick accuracy, and coexistence with WiFi (OSEK load must not
  starve lwIP).
- **Conformance:** organise the tests along the OSEK/VDX OS test plan
  (per-service, per-conformance-class test cases) so coverage can be shown.
- Keep the existing `schedule_logic` tests unchanged.

## 8. Risks

| Risk | Mitigation |
|------|------------|
| Only 8 OSEK priority levels in the default band | Configurable band. Document the trade-off against WiFi/lwIP priorities. |
| FreeRTOS time slicing breaks same-priority semantics | Running-boost scheme (§3.1), covered by host and target tests |
| `longjmp` out of a task body skips application cleanup | That matches OSEK semantics. Extended status forbids `TerminateTask` with resources held or inside a critical section. |
| Tick-hook alarms add ISR latency | Delta list, so only the head is checked per tick. Measure on target. |
| RAM: one stack per task | Per-task stack sizes. Use `uxTaskGetStackHighWaterMark` in a debug build to tune them. |
| Pre/PostTaskHook not called on every preemption | Documented deviation. Trace-macro option later. |
| ESP-IDF FreeRTOS differs from upstream (spinlocks, `xPortInIsrContext`) | Keep all of it in `port/`. The host port provides equivalents. |

## 9. Open questions for review

1. **Direction:** is the OSEK API on top of FreeRTOS what you want, or the reverse?
2. **Conformance target:** full ECC2 as planned, or start with BCC1/ECC1 only?
3. **Configuration:** X-macros first (recommended), or the OIL generator from the start?
4. **Example:** is `blink_osek` enough as a demo, or do you want a WiFi-based example?
5. **OSEK version:** OSEK/VDX OS 2.2.3, or would AUTOSAR OS naming/semantics be preferred?
