/*
 * Static configuration: expands the application's "osek_cfg.h" X-macros into
 * IDs. Tables and compile-time checks are generated in src/os_config.c.
 * Do not include directly; include "os.h".
 *
 * Format of osek_cfg.h (every list is optional):
 *
 *   // Application modes. OSDEFAULTAPPMODE must be first.
 *   #define OS_APPMODES(X)  X(OSDEFAULTAPPMODE) X(ModeService)
 *
 *   //        name  prio  type      sched  stack(bytes)  autostart
 *   #define OS_TASKS(X) \
 *       X(Fetch, 2,    EXTENDED, FULL,  6144,         OS_AUTOSTART(OSDEFAULTAPPMODE)) \
 *       X(Led,   5,    BASIC,    FULL,  2048,         0)
 *
 *   prio:      0 (lowest) .. CONFIG_OSEK_PRIO_LEVELS-1, unique per task (BCC1/ECC1)
 *   type:      BASIC | EXTENDED
 *   sched:     FULL (preemptive) | NON (non-preemptive)
 *   autostart: 0, or OS_AUTOSTART(mode) | OS_AUTOSTART(mode2) ...
 *
 *   //          name         maxallowedvalue  ticksperbase  mincycle  type
 *   #define OS_COUNTERS(X) \
 *       X(SystemTimer, 0xFFFFFFFF,      1,            1,        TICK) \
 *       X(Wheel,       359,             1,            1,        SOFT)
 *
 *   type:      TICK  driven by the FreeRTOS tick (CONFIG_FREERTOS_HZ); at most
 *                    one. It is the system counter (OSMAXALLOWEDVALUE,
 *                    OSTICKSPERBASE, OSMINCYCLE, OSTICKDURATION).
 *              SOFT  advanced by IncrementCounter() (extension, as AUTOSAR)
 *   Each counter also gets OSMAXALLOWEDVALUE_<name>, OSTICKSPERBASE_<name>
 *   and OSMINCYCLE_<name>.
 *
 *   //        name      counter      action         target  event  autostart                       alarmtime  cycletime
 *   #define OS_ALARMS(X) \
 *       X(AlarmLed, SystemTimer, ACTIVATETASK,  Led,    0,     OS_AUTOSTART(OSDEFAULTAPPMODE), 10,        10) \
 *       X(AlarmLog, SystemTimer, ALARMCALLBACK, LogCb,  0,     0,                              0,         0)
 *
 *   action:    ACTIVATETASK (target: a task) | ALARMCALLBACK (target: the
 *              name used in ALARMCALLBACK(name) { ... }) | SETEVENT (target:
 *              a task, event: the mask; needs events, phase 4)
 *   autostart: as for tasks. An autostarted alarm is set with
 *              SetRelAlarm(alarm, alarmtime, cycletime) in StartOS.
 */
#pragma once

#include <stdint.h>

#include "osek_cfg.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#ifndef OS_APPMODES
#define OS_APPMODES(X) X(OSDEFAULTAPPMODE)
#endif

#ifndef OS_TASKS
#define OS_TASKS(X)
#endif

#ifndef OS_COUNTERS
#define OS_COUNTERS(X)
#endif

#ifndef OS_ALARMS
#define OS_ALARMS(X)
#endif

/* FreeRTOS tick rate, the rate of the TICK counter. The port checks it
 * against configTICK_RATE_HZ. */
#ifndef OS_TICK_RATE_HZ
#ifdef CONFIG_FREERTOS_HZ
#define OS_TICK_RATE_HZ CONFIG_FREERTOS_HZ
#else
#define OS_TICK_RATE_HZ 100 /* host: tests/host/FreeRTOSConfig.h */
#endif
#endif

#define OS_AUTOSTART(mode) (1UL << (mode))

/* Application mode IDs */
#define OS_X_APPMODE_ID(name) name,
enum { OS_APPMODES(OS_X_APPMODE_ID) OS_NUM_APPMODES };
#undef OS_X_APPMODE_ID

/* Task IDs */
#define OS_X_TASK_ID(name, prio, type, sched, stack, autostart) name,
enum { OS_TASKS(OS_X_TASK_ID) OS_NUM_TASKS };
#undef OS_X_TASK_ID

/* Task entry declarations */
#define OS_X_TASK_DECL(name, prio, type, sched, stack, autostart) DeclareTask(name);
OS_TASKS(OS_X_TASK_DECL)
#undef OS_X_TASK_DECL

/* Counter IDs (CounterType) */
#define OS_X_COUNTER_ID(name, max, ticksperbase, mincycle, type) name,
enum { OS_COUNTERS(OS_X_COUNTER_ID) OS_NUM_COUNTERS };
#undef OS_X_COUNTER_ID

/* Counter constants (OSEK 2.2.3, 13.6.4) */
#define OS_X_COUNTER_CONST(name, max, ticksperbase, mincycle, type)                         \
    static const uint32_t OSMAXALLOWEDVALUE_##name __attribute__((unused)) = (max);          \
    static const uint32_t OSTICKSPERBASE_##name __attribute__((unused)) = (ticksperbase);    \
    static const uint32_t OSMINCYCLE_##name __attribute__((unused)) = (mincycle);            \
    OS_SYSTEM_COUNTER_##type(name)
/* The TICK counter is the system counter. A second one fails to compile
 * (redefinition of OSMAXALLOWEDVALUE). */
#define OS_SYSTEM_COUNTER_TICK(name)                                                        \
    static const uint32_t OSMAXALLOWEDVALUE __attribute__((unused)) = OSMAXALLOWEDVALUE_##name; \
    static const uint32_t OSTICKSPERBASE __attribute__((unused)) = OSTICKSPERBASE_##name;   \
    static const uint32_t OSMINCYCLE __attribute__((unused)) = OSMINCYCLE_##name;           \
    static const uint32_t OSTICKDURATION __attribute__((unused)) = 1000000000u / OS_TICK_RATE_HZ;
#define OS_SYSTEM_COUNTER_SOFT(name)
OS_COUNTERS(OS_X_COUNTER_CONST)
#undef OS_X_COUNTER_CONST

/* Alarm IDs (AlarmType) */
#define OS_X_ALARM_ID(name, counter, action, target, event, autostart, alarmtime, cycletime) name,
enum { OS_ALARMS(OS_X_ALARM_ID) OS_NUM_ALARMS };
#undef OS_X_ALARM_ID

/* Alarm callback declarations */
#define OS_ALARM_DECL_ACTIVATETASK(target)
#define OS_ALARM_DECL_SETEVENT(target)
#define OS_ALARM_DECL_ALARMCALLBACK(target) extern void OS_ALARMCB_##target(void);
#define OS_X_ALARM_DECL(name, counter, action, target, event, autostart, alarmtime, cycletime) \
    OS_ALARM_DECL_##action(target)
OS_ALARMS(OS_X_ALARM_DECL)
#undef OS_X_ALARM_DECL
