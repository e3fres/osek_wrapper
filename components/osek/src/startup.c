/* Operating system execution control: StartOS, ShutdownOS (OSEK 2.2.3, 13.7). */
#include "os_internal.h"
#include "os_port.h"

os_state_t os_state = {
    .appmode = OSDEFAULTAPPMODE,
    .level = OS_LEVEL_INIT,
};

AppModeType GetActiveApplicationMode(void)
{
    return os_state.appmode;
}

void StartOS(AppModeType Mode)
{
    if (os_state.started) {
        /* StartOS may only be called once, from outside the OS. */
        os_report_error(OSServiceId_StartOS, E_OS_ACCESS);
        return;
    }
    if (Mode >= OS_NUM_APPMODES) {
        /* StartOS has no return value: an unknown mode shuts the OS down. */
        ShutdownOS(E_OS_VALUE);
    }

    os_state.appmode = Mode;
    os_port_init();
    os_task_init(); /* all tasks created, SUSPENDED */
    os_alarm_init();

    os_state.started = true;
    os_state.level = OS_LEVEL_STARTUPHOOK;
    StartupHook();
    os_state.level = OS_LEVEL_TASK;
    os_state.running = true;

    /* Tasks and alarms start together: no autostarted task runs before
     * the autostart alarms are set. */
    os_port_sched_lock();
    os_task_autostart(Mode);
    os_alarm_autostart(Mode); /* also starts the system counter */
    os_port_sched_unlock();

    os_port_start_finish(); /* deletes the calling thread, does not return */
}

void ShutdownOS(StatusType Error)
{
#if OS_STATUS_EXTENDED
    if (os_in_isr1()) {
        os_report_error(OSServiceId_ShutdownOS, E_OS_CALLEVEL);
        return;
    }
    switch (os_state.level) {
    case OS_LEVEL_INIT:
    case OS_LEVEL_TASK:
    case OS_LEVEL_ISR2:
    case OS_LEVEL_ERRORHOOK:
    case OS_LEVEL_STARTUPHOOK:
        break;
    default:
        os_report_error(OSServiceId_ShutdownOS, E_OS_CALLEVEL);
        return;
    }
#endif
    if (os_state.shutting_down) {
        return;
    }
    os_state.shutting_down = true;
    os_state.running = false;
    os_port_stop_tasks(); /* no other OSEK task runs during ShutdownHook */

    os_state.level = OS_LEVEL_SHUTDOWNHOOK;
    ShutdownHook(Error);

    /* Alarms stopped with os_state.running: counters no longer tick. */
    os_port_shutdown(); /* does not return */
}
