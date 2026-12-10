/* Internal OS definitions. Not part of the public API. */
#pragma once

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#include "os.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

/* ------------------------------------------- Kconfig defaults (host builds) */

#ifndef CONFIG_OSEK_PRIO_BASE
#define CONFIG_OSEK_PRIO_BASE 2
#endif
#ifndef CONFIG_OSEK_PRIO_LEVELS
#define CONFIG_OSEK_PRIO_LEVELS 8
#endif
#if !defined(CONFIG_OSEK_STATUS_EXTENDED) && !defined(CONFIG_OSEK_STATUS_STANDARD)
#define CONFIG_OSEK_STATUS_EXTENDED 1
#endif

#if defined(CONFIG_OSEK_STATUS_EXTENDED)
#define OS_STATUS_EXTENDED 1
#else
#define OS_STATUS_EXTENDED 0
#endif

/* ------------------------------------------------ priority mapping (§3.1) */

/* Tasks use even FreeRTOS priorities, resource ceilings the odd one above. */
#define OS_PRIO_TASK(p)     (CONFIG_OSEK_PRIO_BASE + 2 * (p))
#define OS_PRIO_CEILING(c)  (CONFIG_OSEK_PRIO_BASE + 2 * (c) + 1)
#define OS_PRIO_SCHEDULER   OS_PRIO_CEILING(CONFIG_OSEK_PRIO_LEVELS - 1)

/* ------------------------------------------------------- configuration */

typedef enum { OS_TT_BASIC = 0, OS_TT_EXTENDED = 1 } os_task_type_t;
typedef enum { OS_SCHED_FULL = 0, OS_SCHED_NON = 1 } os_sched_t;

typedef struct {
    void (*entry)(void);
    const char *name;
    uint8_t prio;            /* OSEK priority */
    uint8_t type;            /* os_task_type_t */
    uint8_t sched;           /* os_sched_t */
    uint32_t stack_bytes;
    uint32_t autostart;      /* bit mask of application modes */
} os_task_cfg_t;

extern const os_task_cfg_t os_task_cfg[];

/* ------------------------------------------------- task control blocks */

/*
 * Stored task state. RUNNING is stored once the task's body has started;
 * GetTaskState reports such a task as READY while another thread runs
 * (it has been preempted).
 */
typedef struct {
    TaskStateType state;
    uint8_t activations;     /* reserved for BCC2/ECC2 (plan §3.8), always 0 */
    uint8_t resources;       /* number of resources held (phase 3) */
    TaskType chain;          /* ChainTask successor, INVALID_TASK if none */
    jmp_buf exit_ctx;        /* TerminateTask/ChainTask return to the runner */
} os_tcb_t;

extern os_tcb_t os_tcb[];

/* ID range check. The limit is a parameter so a configuration with no
 * objects doesn't trip -Wtype-limits. */
static inline bool os_id_valid(unsigned id, unsigned count)
{
    return id < count;
}

/* Creates all OSEK tasks (suspended). Called by StartOS. */
void os_task_init(void);

/* Activates the autostart tasks of the given mode. Called by StartOS. */
void os_task_autostart(AppModeType mode);

/* ------------------------------------------------- counters and alarms */

typedef enum { OS_COUNTER_TICK = 0, OS_COUNTER_SOFT = 1 } os_counter_type_t;
typedef enum {
    OS_ALARM_ACTIVATETASK = 0,
    OS_ALARM_SETEVENT = 1,
    OS_ALARM_ALARMCALLBACK = 2,
} os_alarm_action_t;

typedef struct {
    AlarmBaseType base;
    uint8_t type;            /* os_counter_type_t */
} os_counter_cfg_t;

typedef struct {
    CounterType counter;
    uint8_t action;          /* os_alarm_action_t */
    TaskType task;           /* ACTIVATETASK, SETEVENT */
    uint32_t event;          /* SETEVENT (phase 4) */
    void (*callback)(void);  /* ALARMCALLBACK */
    uint32_t autostart;      /* bit mask of application modes */
    TickType alarmtime;
    TickType cycletime;
} os_alarm_cfg_t;

extern const os_counter_cfg_t os_counter_cfg[];
extern const os_alarm_cfg_t os_alarm_cfg[];

/*
 * Alarm control block. The armed alarms of a counter form a delta list,
 * sorted by expiry: `delta` is the number of ticks after the previous
 * alarm in the list (after now, for the head). 64 bits: a full counter
 * wrap of a 32-bit counter is 2^32 ticks.
 */
typedef struct os_acb {
    struct os_acb *next;
    uint64_t delta;
    TickType cycle;          /* 0: one-shot */
    bool armed;
} os_acb_t;

typedef struct {
    TickType value;
    os_acb_t *head;          /* armed alarms, by expiry */
} os_ccb_t;

extern os_ccb_t os_ccb[];
extern os_acb_t os_acb[];

/* Resets counters and alarms. Called by StartOS before StartupHook. */
void os_alarm_init(void);

/* Sets the autostart alarms of the given mode and starts the system
 * counter. Called by StartOS after the task autostart. */
void os_alarm_autostart(AppModeType mode);

/* ---------------------------------------------------------- OS state */

typedef enum {
    OS_LEVEL_INIT = 0,       /* before StartOS */
    OS_LEVEL_TASK,
    OS_LEVEL_ISR2,
    OS_LEVEL_ERRORHOOK,
    OS_LEVEL_PRETASKHOOK,
    OS_LEVEL_POSTTASKHOOK,
    OS_LEVEL_STARTUPHOOK,
    OS_LEVEL_SHUTDOWNHOOK,
    OS_LEVEL_ALARMCALLBACK,
} os_level_t;

typedef struct {
    AppModeType appmode;
    bool started;
    bool running;            /* tasks may be activated: after StartupHook, before ShutdownOS */
    bool shutting_down;
    os_level_t level;
    OSServiceIdType error_service;
    /* Interrupt state (interrupt.c). Global, not per context: a context
     * with interrupts masked can't be preempted, and a category 2 ISR
     * only runs while they are unmasked. */
    uint8_t isr2_nesting;      /* active category 2 ISRs */
    bool int_all_disabled;     /* DisableAllInterrupts */
    uint16_t int_all_nesting;  /* SuspendAllInterrupts */
    uint16_t int_os_nesting;   /* SuspendOSInterrupts */
} os_state_t;

extern os_state_t os_state;

/* True while the caller has interrupts disabled or suspended. */
static inline bool os_int_locked(void)
{
    return os_state.int_all_disabled || os_state.int_all_nesting != 0 ||
           os_state.int_os_nesting != 0;
}

/* Undoes every Disable/Suspend still in effect (a task or ISR ended with
 * interrupts masked). */
void os_int_force_unlock(void);

/* True in an interrupt that isn't a category 2 ISR: category 1, or a plain
 * ESP-IDF interrupt handler. Only the interrupt services are allowed there.
 * A category 1 ISR nested in a category 2 ISR isn't detected. */
bool os_in_isr1(void);

/* Report an error to ErrorHook (if not already inside it). */
void os_report_error(OSServiceIdType service, StatusType status);
