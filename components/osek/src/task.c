/*
 * Task management (OSEK 2.2.3, 13.2), conformance classes BCC1/ECC1:
 * one activation per task, one task per priority. See plan §3.2.
 *
 * Every OSEK task is a static FreeRTOS task running runner(). It waits for
 * an activation, runs the TASK() body, and TerminateTask/ChainTask
 * longjmp back to it.
 */
#include <stdint.h>

#include "os_internal.h"
#include "os_port.h"

os_tcb_t os_tcb[OS_NUM_TASKS + 1];

/* True while tasks may be activated: after StartupHook, before ShutdownOS. */
static inline bool os_running(void)
{
    return os_state.running;
}

/* Activates `id` if it is suspended. Returns E_OK or E_OS_LIMIT.
 * No ErrorHook; callers report. */
static StatusType task_activate(TaskType id)
{
    StatusType st = E_OK;
    os_port_enter_critical();
    if (os_tcb[id].state != SUSPENDED) {
        st = E_OS_LIMIT; /* BCC1/ECC1: no queued activations */
    } else {
        os_tcb[id].state = READY;
    }
    os_port_exit_critical();
    if (st == E_OK) {
        os_port_task_notify(id); /* a higher-priority task preempts here */
    }
    return st;
}

/* Called by the runner after the body has ended (TerminateTask, ChainTask
 * or a missing TerminateTask). The ChainTask successor is only woken here,
 * once the caller is SUSPENDED, so it never sees its predecessor running. */
static void task_finish(TaskType id)
{
    os_tcb_t *t = &os_tcb[id];

    os_port_sched_lock();
    os_port_enter_critical();
    TaskType chain = t->chain;
    t->chain = INVALID_TASK;
    t->state = chain == id ? READY : SUSPENDED;
    os_port_exit_critical();

    os_port_set_priority(id, OS_PRIO_TASK(os_task_cfg[id].prio));
    if (chain != INVALID_TASK) {
        os_port_task_notify(chain);
    }
    os_port_sched_unlock(); /* the highest ready task runs now */
}

static void runner(void *arg)
{
    const TaskType id = (TaskType)(uintptr_t)arg;
    os_tcb_t *const t = &os_tcb[id];
    const os_task_cfg_t *const c = &os_task_cfg[id];

    for (;;) {
        os_port_wait_activation();

        os_port_enter_critical();
        t->state = RUNNING;
        if (c->sched == OS_SCHED_NON) {
            /* Raising the own priority never switches tasks, so this is
             * safe inside the critical section on both ports. */
            os_port_set_priority(id, OS_PRIO_SCHEDULER);
        }
        os_port_exit_critical();

        PreTaskHook();
        if (setjmp(t->exit_ctx) == 0) {
            c->entry();
            /* The body returned without TerminateTask/ChainTask. */
#if OS_STATUS_EXTENDED
            os_report_error(OSServiceId_TerminateTask, E_OS_SYS_MISSINGEND);
#endif
        }
        if (os_int_locked()) {
            /* Ended with interrupts masked (returned from the body, or
             * TerminateTask in standard status): unmask them, or nothing
             * else could run. */
            os_int_force_unlock();
#if OS_STATUS_EXTENDED
            os_report_error(OSServiceId_TerminateTask, E_OS_SYS_DISABLEDINT);
#endif
        }
        PostTaskHook();
        task_finish(id);
    }
}

void os_task_init(void)
{
    for (TaskType i = 0; i != OS_NUM_TASKS; i++) {
        os_tcb[i].state = SUSPENDED;
        os_tcb[i].activations = 0;
        os_tcb[i].resources = 0;
        os_tcb[i].chain = INVALID_TASK;
        os_port_task_create(i, runner, (void *)(uintptr_t)i);
    }
}

void os_task_autostart(AppModeType mode)
{
    /* All autostart tasks become ready together; the highest runs first. */
    os_port_sched_lock();
    for (TaskType i = 0; i != OS_NUM_TASKS; i++) {
        if (os_task_cfg[i].autostart & (1UL << mode)) {
            (void)task_activate(i);
        }
    }
    os_port_sched_unlock();
}

/* The calling OSEK task, or INVALID_TASK when called from an ISR or from a
 * thread that isn't an OSEK task. */
static TaskType task_level_caller(void)
{
    if (os_port_in_isr()) {
        return INVALID_TASK;
    }
    return os_port_current_task();
}

/* ------------------------------------------------------------ services */

StatusType ActivateTask(TaskType TaskID)
{
    StatusType st;
#if OS_STATUS_EXTENDED
    if (!os_running() || os_in_isr1()) {
        st = E_OS_CALLEVEL;
    } else if (os_int_locked()) {
        st = E_OS_SYS_DISABLEDINT;
    } else if (!os_id_valid(TaskID, OS_NUM_TASKS)) {
        st = E_OS_ID;
    } else
#endif
    {
        st = task_activate(TaskID);
    }
    if (st != E_OK) {
        os_report_error(OSServiceId_ActivateTask, st);
    }
    return st;
}

StatusType TerminateTask(void)
{
    /* The call level is always checked: longjmp needs a valid task. */
    TaskType self = task_level_caller();
    StatusType st = E_OK;
    if (self == INVALID_TASK) {
        st = E_OS_CALLEVEL;
    }
#if OS_STATUS_EXTENDED
    else if (os_int_locked()) {
        st = E_OS_SYS_DISABLEDINT;
    } else if (os_tcb[self].resources != 0) {
        st = E_OS_RESOURCE;
    }
#endif
    if (st != E_OK) {
        os_report_error(OSServiceId_TerminateTask, st);
        return st;
    }
    longjmp(os_tcb[self].exit_ctx, 1);
}

StatusType ChainTask(TaskType TaskID)
{
    TaskType self = task_level_caller();
    StatusType st = E_OK;
    if (self == INVALID_TASK) {
        st = E_OS_CALLEVEL;
    }
#if OS_STATUS_EXTENDED
    else if (os_int_locked()) {
        st = E_OS_SYS_DISABLEDINT;
    } else if (!os_id_valid(TaskID, OS_NUM_TASKS)) {
        st = E_OS_ID;
    } else if (os_tcb[self].resources != 0) {
        st = E_OS_RESOURCE;
    }
#endif
    if (st == E_OK) {
        os_port_enter_critical();
        if (TaskID != self) {
            /* Chaining to itself is one activation of the same task. */
            if (os_tcb[TaskID].state != SUSPENDED) {
                st = E_OS_LIMIT;
            } else {
                os_tcb[TaskID].state = READY; /* woken in task_finish */
            }
        }
        if (st == E_OK) {
            os_tcb[self].chain = TaskID;
        }
        os_port_exit_critical();
    }
    if (st != E_OK) {
        os_report_error(OSServiceId_ChainTask, st);
        return st;
    }
    longjmp(os_tcb[self].exit_ctx, 1);
}

StatusType Schedule(void)
{
    TaskType self = task_level_caller();
    StatusType st = E_OK;
#if OS_STATUS_EXTENDED
    if (self == INVALID_TASK) {
        st = E_OS_CALLEVEL;
    } else if (os_int_locked()) {
        st = E_OS_SYS_DISABLEDINT;
    } else if (os_tcb[self].resources != 0) {
        st = E_OS_RESOURCE;
    }
#endif
    if (st != E_OK) {
        os_report_error(OSServiceId_Schedule, st);
        return st;
    }
    if (self != INVALID_TASK && os_task_cfg[self].sched == OS_SCHED_NON) {
        /* Drop to the task's own priority so every higher-priority ready
         * task runs (lowering the own priority yields), then take the
         * scheduler back. A preemptive task has nothing to do. */
        os_port_set_priority(self, OS_PRIO_TASK(os_task_cfg[self].prio));
        os_port_set_priority(self, OS_PRIO_SCHEDULER);
    }
    return E_OK;
}

StatusType GetTaskID(TaskRefType TaskID)
{
#if OS_STATUS_EXTENDED
    if (os_in_isr1()) {
        os_report_error(OSServiceId_GetTaskID, E_OS_CALLEVEL);
        return E_OS_CALLEVEL;
    }
#endif
    /* From an ISR this is the interrupted task (if it is an OSEK task). */
    TaskType id = os_port_current_task();
    if (id != INVALID_TASK && os_tcb[id].state != RUNNING) {
        id = INVALID_TASK; /* runner between activations */
    }
    *TaskID = id;
    return E_OK;
}

StatusType GetTaskState(TaskType TaskID, TaskStateRefType State)
{
#if OS_STATUS_EXTENDED
    StatusType st = E_OK;
    if (os_in_isr1()) {
        st = E_OS_CALLEVEL;
    } else if (!os_id_valid(TaskID, OS_NUM_TASKS)) {
        st = E_OS_ID;
    }
    if (st != E_OK) {
        os_report_error(OSServiceId_GetTaskState, st);
        return st;
    }
#endif
    TaskStateType s = os_tcb[TaskID].state;
    if (s == RUNNING && os_port_current_task() != TaskID) {
        s = READY; /* started, but preempted by the calling thread */
    }
    *State = s;
    return E_OK;
}
