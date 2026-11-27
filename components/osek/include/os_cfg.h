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
 */
#pragma once

#include "osek_cfg.h"

#ifndef OS_APPMODES
#define OS_APPMODES(X) X(OSDEFAULTAPPMODE)
#endif

#ifndef OS_TASKS
#define OS_TASKS(X)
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
