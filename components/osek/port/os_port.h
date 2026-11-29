/*
 * Port interface: the only place the OSEK core touches FreeRTOS.
 * Implemented by os_port_freertos.c for ESP-IDF and for the upstream
 * FreeRTOS POSIX port used in host tests.
 *
 * Locking rule for the core: OSEK state is changed inside
 * os_port_enter_critical()/os_port_exit_critical(), and no call that can
 * switch tasks (notify, lowering a priority) is made in there. On the POSIX
 * port a yield inside a critical section switches threads immediately; on
 * ESP-IDF it is deferred. Calls that switch tasks go between
 * os_port_sched_lock()/os_port_sched_unlock() when several must take effect
 * together, so both ports behave the same.
 */
#pragma once

#include <stdbool.h>

#include "os.h"

/* Called once by StartOS before anything else. */
void os_port_init(void);

/* Creates the FreeRTOS task for OSEK task `id` from its static stack, at
 * FreeRTOS priority OS_PRIO_TASK(prio). It runs entry(arg) right away;
 * entry is expected to block in os_port_wait_activation(). */
void os_port_task_create(TaskType id, void (*entry)(void *arg), void *arg);

/* OSEK task running on the calling thread (the interrupted one when called
 * from an ISR), or INVALID_TASK for other threads. */
TaskType os_port_current_task(void);

/* Wakes task `id` from os_port_wait_activation(). Task or ISR context.
 * Latched: a wakeup sent before the task waits is not lost. */
void os_port_task_notify(TaskType id);

/* Blocks the calling OSEK task until os_port_task_notify(). */
void os_port_wait_activation(void);

/* Sets / reads the FreeRTOS priority of task `id`. Task context only.
 * Lowering the caller's own priority may switch tasks. */
void os_port_set_priority(TaskType id, unsigned prio);
unsigned os_port_get_priority(TaskType id);

/* Scheduler lock (vTaskSuspendAll). Task context only. Wakeups and priority
 * changes made while locked take effect together on unlock. */
void os_port_sched_lock(void);
void os_port_sched_unlock(void);

/* Critical section protecting OSEK state. Task or ISR context, nests. */
void os_port_enter_critical(void);
void os_port_exit_critical(void);

/* Ends StartOS: deletes the calling thread (app_main on ESP-IDF). */
__attribute__((noreturn)) void os_port_start_finish(void);

/* Suspends every OSEK task except the caller. Used by ShutdownOS. */
void os_port_stop_tasks(void);

/* Ends ShutdownOS: stops the OSEK layer for good. ESP-IDF either parks
 * (other ESP-IDF tasks keep running) or restarts, see CONFIG_OSEK_SHUTDOWN_*.
 * On the host port the scheduler is ended so the test process can exit. */
__attribute__((noreturn)) void os_port_shutdown(void);

/* True when called from interrupt context. */
bool os_port_in_isr(void);
