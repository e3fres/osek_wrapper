/* Error reporting to ErrorHook (OSEK 2.2.3, 11.1). */
#include "os_internal.h"

void os_report_error(OSServiceIdType service, StatusType status)
{
    if (os_state.level == OS_LEVEL_ERRORHOOK) {
        return; /* no recursive ErrorHook calls */
    }
    os_level_t saved = os_state.level;
    os_state.error_service = service;
    os_state.level = OS_LEVEL_ERRORHOOK;
    ErrorHook(status);
    os_state.level = saved;
    os_state.error_service = OSServiceId_None;
}

OSServiceIdType os_error_service_id(void)
{
    return os_state.error_service;
}
