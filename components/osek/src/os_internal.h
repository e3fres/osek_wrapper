/* Internal OS definitions. Not part of the public API. */
#pragma once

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
} os_level_t;

typedef struct {
    AppModeType appmode;
    bool started;
    bool shutting_down;
    os_level_t level;
    OSServiceIdType error_service;
} os_state_t;

extern os_state_t os_state;

/* Report an error to ErrorHook (if not already inside it). */
void os_report_error(OSServiceIdType service, StatusType status);
