/* BCC1 task scenario (tests/scenarios/test_tasks.c): basic tasks only. */
#pragma once

/*          name        prio  type   sched  stack  autostart */
#define OS_TASKS(X) \
    X(TaskDriver,  1,    BASIC, FULL,  8192,  OS_AUTOSTART(OSDEFAULTAPPMODE)) \
    X(TaskNon,     2,    BASIC, NON,   3072,  0) \
    X(TaskB,       3,    BASIC, FULL,  3072,  0) \
    X(TaskC,       5,    BASIC, FULL,  3072,  0) \
    X(TaskAuto,    7,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE))
