/*
 * OSEK/VDX OS 2.2.3 API on top of FreeRTOS (ESP-IDF).
 * Conformance classes BCC1 and ECC1. See docs/plan.md.
 *
 * The application provides "osek_cfg.h" with the static configuration as
 * X-macros (see os_cfg.h for the format). Include only this header.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ types */

typedef uint8_t StatusType;

/* Standard status codes (OSEK/VDX OS 2.2.3, 13.1) */
#define E_OK            ((StatusType)0)
#define E_OS_ACCESS     ((StatusType)1)
#define E_OS_CALLEVEL   ((StatusType)2)
#define E_OS_ID         ((StatusType)3)
#define E_OS_LIMIT      ((StatusType)4)
#define E_OS_NOFUNC     ((StatusType)5)
#define E_OS_RESOURCE   ((StatusType)6)
#define E_OS_STATE      ((StatusType)7)
#define E_OS_VALUE      ((StatusType)8)

/* Implementation specific status codes start here */
#define E_OS_SYS_FIRST  ((StatusType)32)

/* A task body returned without TerminateTask/ChainTask (extended status).
 * The task is terminated as if it had called TerminateTask. */
#define E_OS_SYS_MISSINGEND ((StatusType)(E_OS_SYS_FIRST + 0))

/* A service that may reschedule was called while interrupts are disabled or
 * suspended (extended status), or a task or category 2 ISR ended with
 * interrupts still disabled or suspended (they are enabled again). */
#define E_OS_SYS_DISABLEDINT ((StatusType)(E_OS_SYS_FIRST + 1))

typedef uint8_t  TaskType;
typedef TaskType *TaskRefType;
typedef uint8_t  TaskStateType;
typedef TaskStateType *TaskStateRefType;

#define RUNNING     ((TaskStateType)0)
#define WAITING     ((TaskStateType)1)
#define READY       ((TaskStateType)2)
#define SUSPENDED   ((TaskStateType)3)

#define INVALID_TASK ((TaskType)0xFF)

typedef uint8_t AppModeType;

/* Counters and alarms (13.6) */
typedef uint32_t TickType;
typedef TickType *TickRefType;

typedef struct {
    TickType maxallowedvalue; /* the counter wraps to 0 after this value */
    TickType ticksperbase;    /* ticks per counter-specific unit (information only) */
    TickType mincycle;        /* smallest cycle allowed for a cyclic alarm */
} AlarmBaseType;
typedef AlarmBaseType *AlarmBaseRefType;

typedef uint8_t AlarmType;
typedef uint8_t CounterType; /* extension (AUTOSAR): IncrementCounter */

/* Service identifiers, used by ErrorHook via OSErrorGetServiceId() */
typedef enum {
    OSServiceId_None = 0,
    OSServiceId_ActivateTask,
    OSServiceId_TerminateTask,
    OSServiceId_ChainTask,
    OSServiceId_Schedule,
    OSServiceId_GetTaskID,
    OSServiceId_GetTaskState,
    OSServiceId_EnableAllInterrupts,
    OSServiceId_DisableAllInterrupts,
    OSServiceId_ResumeAllInterrupts,
    OSServiceId_SuspendAllInterrupts,
    OSServiceId_ResumeOSInterrupts,
    OSServiceId_SuspendOSInterrupts,
    OSServiceId_GetResource,
    OSServiceId_ReleaseResource,
    OSServiceId_SetEvent,
    OSServiceId_ClearEvent,
    OSServiceId_GetEvent,
    OSServiceId_WaitEvent,
    OSServiceId_GetAlarmBase,
    OSServiceId_GetAlarm,
    OSServiceId_SetRelAlarm,
    OSServiceId_SetAbsAlarm,
    OSServiceId_CancelAlarm,
    OSServiceId_GetActiveApplicationMode,
    OSServiceId_StartOS,
    OSServiceId_ShutdownOS,
    /* Implementation specific: reported when a category 2 ISR returns. */
    OSServiceId_ISR,
    /* Extension (AUTOSAR) */
    OSServiceId_IncrementCounter,
} OSServiceIdType;

/* ------------------------------------------------- constructional elements */

#define TASK(name)          void OS_TASK_##name(void)
#define DeclareTask(name)   extern void OS_TASK_##name(void)

/*
 * Category 2 interrupt service routine (OSEK 2.2.3, 12.4 and 13.3):
 *
 *   ISR(TimerIsr) { ActivateTask(Worker); }
 *
 * defines the body and a wrapper `void OS_ISR_TimerIsr(void *arg)`. The
 * wrapper is the interrupt handler: register it with esp_intr_alloc() or
 * gpio_isr_handler_add(), or call it from a driver callback (gptimer
 * on_alarm). Rescheduling happens when the outermost interrupt returns.
 * Don't register it with ESP_INTR_FLAG_IRAM: the OS code is not in IRAM.
 *
 * Any other interrupt handler is category 1: it may only use the
 * interrupt services below (Enable/Disable/Suspend/Resume...).
 */
typedef struct {
    uint8_t level; /* internal: call level of the interrupted context */
} os_isr_frame_t;

void os_isr2_enter(os_isr_frame_t *frame);
void os_isr2_exit(const os_isr_frame_t *frame);

#define DeclareAlarm(name)      /* alarms are declared by the configuration */
#define ALARMCALLBACK(name)     void OS_ALARMCB_##name(void)

#define DeclareISR(name) extern void OS_ISR_##name(void *arg)
#define ISR(name)                                                                           \
    static void OS_ISR_BODY_##name(void);                                                   \
    DeclareISR(name);                                                                       \
    void OS_ISR_##name(void *arg)                                                           \
    {                                                                                       \
        os_isr_frame_t os_isr_frame_;                                                       \
        (void)arg;                                                                          \
        os_isr2_enter(&os_isr_frame_);                                                      \
        OS_ISR_BODY_##name();                                                               \
        os_isr2_exit(&os_isr_frame_);                                                       \
    }                                                                                       \
    static void OS_ISR_BODY_##name(void)

/* ------------------------------------------------------- configuration */

#include "os_cfg.h"

/* ------------------------------------------------------- OS services */

/* Task management (13.2) */
StatusType ActivateTask(TaskType TaskID);
StatusType TerminateTask(void);
StatusType ChainTask(TaskType TaskID);
StatusType Schedule(void);
StatusType GetTaskID(TaskRefType TaskID);
StatusType GetTaskState(TaskType TaskID, TaskStateRefType State);

/* Interrupt handling (13.3). Task, category 1 and category 2 ISR level.
 * Disable/EnableAllInterrupts don't nest; the Suspend/Resume pairs do. A
 * Resume or Enable without a matching Suspend or Disable is ignored. */
void EnableAllInterrupts(void);
void DisableAllInterrupts(void);
void ResumeAllInterrupts(void);
void SuspendAllInterrupts(void);
void ResumeOSInterrupts(void);
void SuspendOSInterrupts(void);

/* Alarms (13.6). Task and category 2 ISR level. An alarm callback runs at
 * the interrupt level of the counter (the FreeRTOS tick for a TICK
 * counter) and may only use Suspend/ResumeAllInterrupts. */
StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info);
StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick);
StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle);
StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle);
StatusType CancelAlarm(AlarmType AlarmID);

/* Extension (AUTOSAR): advances a SOFT counter by one tick and runs the
 * actions of the alarms that expire. Task and category 2 ISR level. */
StatusType IncrementCounter(CounterType CounterID);

/* Operating system execution control (13.7) */
AppModeType GetActiveApplicationMode(void);
void StartOS(AppModeType Mode);
void ShutdownOS(StatusType Error);

/* ------------------------------------------------------- hook routines */

/* Hooks have weak empty defaults; define them in the application to use them. */
void ErrorHook(StatusType Error);
void PreTaskHook(void);
void PostTaskHook(void);
void StartupHook(void);
void ShutdownHook(StatusType Error);

/* Error information for ErrorHook (valid only inside ErrorHook) */
OSServiceIdType os_error_service_id(void);
#define OSErrorGetServiceId() os_error_service_id()

#ifdef __cplusplus
}
#endif
