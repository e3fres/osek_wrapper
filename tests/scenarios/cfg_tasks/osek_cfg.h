/* Configuration with tasks and two application modes (tasks don't run yet in phase 1). */
#pragma once

#define OS_APPMODES(X) X(OSDEFAULTAPPMODE) X(ModeService)

/*          name      prio  type      sched  stack  autostart */
#define OS_TASKS(X) \
    X(TaskLow,    1,    BASIC,    FULL,  2048,  OS_AUTOSTART(OSDEFAULTAPPMODE)) \
    X(TaskHigh,   6,    EXTENDED, FULL,  4096,  0) \
    X(TaskNonPre, 3,    BASIC,    NON,   3072,  OS_AUTOSTART(OSDEFAULTAPPMODE) | OS_AUTOSTART(ModeService))
