/*
 * FreeRTOS port: ESP-IDF (ESP_PLATFORM) and upstream FreeRTOS (host tests,
 * POSIX port). Differences between the two are kept in this file.
 */
#include "os_port.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "os_internal.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "osek";
#endif

/* Priorities used by the OSEK band must exist in this FreeRTOS build. */
_Static_assert(OS_PRIO_SCHEDULER < configMAX_PRIORITIES,
               "OSEK priority band exceeds configMAX_PRIORITIES");
#if defined(CONFIG_LWIP_TCPIP_TASK_PRIO) && (OS_PRIO_SCHEDULER >= CONFIG_LWIP_TCPIP_TASK_PRIO)
#warning "OSEK priority band reaches the lwIP task priority; networking may stall"
#endif

void os_port_init(void)
{
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "StartOS: mode %u, %u task(s), FreeRTOS prio %d..%d",
             (unsigned)os_state.appmode, (unsigned)OS_NUM_TASKS, OS_PRIO_TASK(0),
             OS_PRIO_SCHEDULER);
#endif
}

void os_port_start_finish(void)
{
    vTaskDelete(NULL);
    for (;;) {
        /* not reached */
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

bool os_port_in_isr(void)
{
#ifdef ESP_PLATFORM
    return xPortInIsrContext() != 0;
#else
    return false; /* the POSIX port has no interrupt context */
#endif
}
