/*
 * Configuration tables and compile-time checks, generated from the
 * application's osek_cfg.h X-macros. Kept free of FreeRTOS headers so the
 * checks can be compile-tested on their own (tests/compile_fail).
 */
#include "os_internal.h"

/* ----------------------------------------------------- global limits */

_Static_assert(CONFIG_OSEK_PRIO_LEVELS >= 1 && CONFIG_OSEK_PRIO_LEVELS <= 16,
               "CONFIG_OSEK_PRIO_LEVELS must be 1..16");
_Static_assert(OS_NUM_APPMODES >= 1 && OS_NUM_APPMODES <= 32,
               "1..32 application modes are supported");
_Static_assert(OSDEFAULTAPPMODE == 0, "OSDEFAULTAPPMODE must be the first application mode");
_Static_assert(OS_NUM_TASKS <= CONFIG_OSEK_PRIO_LEVELS,
               "BCC1/ECC1: more tasks than priority levels");

/* ------------------------------------------------------ per-task checks */

#define OS_X_TASK_CHECK(name, prio, type, sched, stack, autostart)                          \
    _Static_assert((prio) >= 0 && (prio) < CONFIG_OSEK_PRIO_LEVELS,                         \
                   "task " #name ": priority out of range 0..CONFIG_OSEK_PRIO_LEVELS-1");   \
    _Static_assert((stack) >= 1024, "task " #name ": stack must be at least 1024 bytes");    \
    _Static_assert(((unsigned long)(autostart) >> OS_NUM_APPMODES) == 0,                    \
                   "task " #name ": autostart refers to an unknown application mode");      \
    _Static_assert(OS_TT_##type == OS_TT_BASIC || OS_TT_##type == OS_TT_EXTENDED,           \
                   "task " #name ": type must be BASIC or EXTENDED");                       \
    _Static_assert(OS_SCHED_##sched == OS_SCHED_FULL || OS_SCHED_##sched == OS_SCHED_NON,   \
                   "task " #name ": sched must be FULL or NON");
OS_TASKS(OS_X_TASK_CHECK)
#undef OS_X_TASK_CHECK

/* BCC1/ECC1: one task per priority. Unique iff the sum of the priority bits
 * equals their OR. */
#define OS_X_PRIO_SUM(name, prio, type, sched, stack, autostart) + (1UL << (prio))
#define OS_X_PRIO_OR(name, prio, type, sched, stack, autostart)  | (1UL << (prio))
_Static_assert((0UL OS_TASKS(OS_X_PRIO_SUM)) == (0UL OS_TASKS(OS_X_PRIO_OR)),
               "BCC1/ECC1: two tasks have the same priority");
#undef OS_X_PRIO_SUM
#undef OS_X_PRIO_OR

/* ----------------------------------------------------------- tables */

#define OS_X_TASK_CFG(name, prio, type, sched, stack, autostart)                            \
    {OS_TASK_##name, #name, (prio), OS_TT_##type, OS_SCHED_##sched, (stack), (autostart)},
const os_task_cfg_t os_task_cfg[OS_NUM_TASKS + 1] = {
    OS_TASKS(OS_X_TASK_CFG)
    {0}, /* sentinel, keeps the array non-empty */
};
#undef OS_X_TASK_CFG
