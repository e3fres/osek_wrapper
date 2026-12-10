/*
 * FreeRTOS port: ESP-IDF (ESP_PLATFORM) and upstream FreeRTOS (host tests,
 * POSIX port). Differences between the two are kept in this file.
 */
#include "os_port.h"

#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "os_internal.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "osek";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
#endif

/* Priorities used by the OSEK band must exist in this FreeRTOS build. */
_Static_assert(OS_PRIO_SCHEDULER < configMAX_PRIORITIES,
               "OSEK priority band exceeds configMAX_PRIORITIES");
#if defined(CONFIG_LWIP_TCPIP_TASK_PRIO) && (OS_PRIO_SCHEDULER >= CONFIG_LWIP_TCPIP_TASK_PRIO)
#warning "OSEK priority band reaches the lwIP task priority; networking may stall"
#endif
#if configTASK_NOTIFICATION_ARRAY_ENTRIES < 2
#error "OSEK needs 2 task notification indexes (CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES=2)"
#endif

/* Notification indexes (plan §3.3) */
#define OS_NOTIFY_ACTIVATION 0

/* ------------------------------------------------- static task memory */

/* Stack sizes are in bytes in the configuration. ESP-IDF's StackType_t is a
 * byte; upstream FreeRTOS counts words. */
#define OS_X_TASK_MEM(name, prio, type, sched, stack, autostart)                            \
    static StackType_t os_stack_##name[(stack) / sizeof(StackType_t)]                      \
        __attribute__((aligned(16)));                                                       \
    static StaticTask_t os_task_mem_##name;
OS_TASKS(OS_X_TASK_MEM)
#undef OS_X_TASK_MEM

#define OS_X_STACK_PTR(name, prio, type, sched, stack, autostart) os_stack_##name,
static StackType_t *const s_stack[OS_NUM_TASKS + 1] = {OS_TASKS(OS_X_STACK_PTR) NULL};
#undef OS_X_STACK_PTR

#define OS_X_TASK_MEM_PTR(name, prio, type, sched, stack, autostart) &os_task_mem_##name,
static StaticTask_t *const s_task_mem[OS_NUM_TASKS + 1] = {OS_TASKS(OS_X_TASK_MEM_PTR) NULL};
#undef OS_X_TASK_MEM_PTR

static TaskHandle_t s_handle[OS_NUM_TASKS + 1];

/* ------------------------------------------------------------ tasks */

void os_port_init(void)
{
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "StartOS: mode %u, %u task(s), FreeRTOS prio %d..%d",
             (unsigned)os_state.appmode, (unsigned)OS_NUM_TASKS, OS_PRIO_TASK(0),
             OS_PRIO_SCHEDULER);
#endif
}

void os_port_task_create(TaskType id, void (*entry)(void *arg), void *arg)
{
    const os_task_cfg_t *c = &os_task_cfg[id];
    uint32_t depth = c->stack_bytes / sizeof(StackType_t);
#ifdef ESP_PLATFORM
    /* Everything OSEK runs on one core (plan §1, multi-core out of scope). */
    s_handle[id] = xTaskCreateStaticPinnedToCore(entry, c->name, depth, arg,
                                                 OS_PRIO_TASK(c->prio), s_stack[id],
                                                 s_task_mem[id], 0);
#else
    s_handle[id] = xTaskCreateStatic(entry, c->name, depth, arg, OS_PRIO_TASK(c->prio),
                                     s_stack[id], s_task_mem[id]);
#endif
    configASSERT(s_handle[id] != NULL);
}

TaskType os_port_current_task(void)
{
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    for (TaskType i = 0; i != OS_NUM_TASKS; i++) {
        if (s_handle[i] == self) {
            return i;
        }
    }
    return INVALID_TASK;
}

void os_port_task_notify(TaskType id)
{
#ifdef ESP_PLATFORM
    if (os_port_in_isr()) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveIndexedFromISR(s_handle[id], OS_NOTIFY_ACTIVATION, &woken);
        portYIELD_FROM_ISR(woken); /* the switch happens when the interrupt returns */
        return;
    }
#endif
    /* Host: a simulated ISR holds the scheduler lock, so the woken task
     * runs at os_port_isr_exit(). */
    xTaskNotifyGiveIndexed(s_handle[id], OS_NOTIFY_ACTIVATION);
}

void os_port_wait_activation(void)
{
    (void)ulTaskNotifyTakeIndexed(OS_NOTIFY_ACTIVATION, pdTRUE, portMAX_DELAY);
}

void os_port_set_priority(TaskType id, unsigned prio)
{
    vTaskPrioritySet(s_handle[id], (UBaseType_t)prio);
}

unsigned os_port_get_priority(TaskType id)
{
    return (unsigned)uxTaskPriorityGet(s_handle[id]);
}

void os_port_sched_lock(void)
{
    vTaskSuspendAll();
}

void os_port_sched_unlock(void)
{
    (void)xTaskResumeAll();
}

void os_port_enter_critical(void)
{
#ifdef ESP_PLATFORM
    portENTER_CRITICAL_SAFE(&s_lock);
#else
    taskENTER_CRITICAL();
#endif
}

void os_port_exit_critical(void)
{
#ifdef ESP_PLATFORM
    portEXIT_CRITICAL_SAFE(&s_lock);
#else
    taskEXIT_CRITICAL();
#endif
}

/* ------------------------------------------------- startup / shutdown */

void os_port_start_finish(void)
{
    vTaskDelete(NULL);
    for (;;) {
        /* not reached */
    }
}

void os_port_stop_tasks(void)
{
    if (os_port_in_isr()) {
        return; /* can't suspend from an ISR; os_port_shutdown restarts instead */
    }
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    for (TaskType i = 0; i != OS_NUM_TASKS; i++) {
        if (s_handle[i] != NULL && s_handle[i] != self) {
            vTaskSuspend(s_handle[i]);
        }
    }
}

void os_port_shutdown(void)
{
#ifdef ESP_PLATFORM
#if CONFIG_OSEK_SHUTDOWN_RESTART
    esp_restart();
#else
    ESP_LOGW(TAG, "ShutdownOS: OSEK stopped");
    if (os_port_in_isr()) {
        /* Can't park an interrupt; restarting is the only safe option. */
        esp_restart();
    }
    for (;;) {
        vTaskSuspend(NULL);
    }
#endif
#else
    /* Host: hand control back to main() after vTaskStartScheduler(). */
    vTaskEndScheduler();
    for (;;) {
        vTaskSuspend(NULL);
    }
#endif
}

/* ---------------------------------------------------------- interrupts */

#ifdef ESP_PLATFORM

bool os_port_in_isr(void)
{
    return xPortInIsrContext() != 0;
}

unsigned os_port_int_disable_all(void)
{
    /* Raises the interrupt threshold: works in task and ISR context. */
    return (unsigned)portSET_INTERRUPT_MASK_FROM_ISR();
}

void os_port_int_restore_all(unsigned state)
{
    portCLEAR_INTERRUPT_MASK_FROM_ISR((UBaseType_t)state);
}

void os_port_int_suspend_os(void)
{
    portENTER_CRITICAL_SAFE(&s_lock);
}

void os_port_int_resume_os(void)
{
    portEXIT_CRITICAL_SAFE(&s_lock);
}

void os_port_isr_enter(void)
{
}

void os_port_isr_exit(void)
{
}

#else /* host: FreeRTOS POSIX port */

static volatile unsigned s_isr_depth; /* simulated interrupt nesting */

bool os_port_in_isr(void)
{
    return s_isr_depth != 0;
}

/* No real interrupts: masking is a critical section, which keeps the
 * FreeRTOS tick (a signal) and other threads out. */
unsigned os_port_int_disable_all(void)
{
    taskENTER_CRITICAL();
    return 0;
}

void os_port_int_restore_all(unsigned state)
{
    (void)state;
    taskEXIT_CRITICAL();
}

void os_port_int_suspend_os(void)
{
    taskENTER_CRITICAL();
}

void os_port_int_resume_os(void)
{
    taskEXIT_CRITICAL();
}

void os_port_isr_enter(void)
{
    vTaskSuspendAll();
    s_isr_depth++;
}

void os_port_isr_exit(void)
{
    s_isr_depth--;
    (void)xTaskResumeAll(); /* a task woken by the ISR runs now */
}

#endif
