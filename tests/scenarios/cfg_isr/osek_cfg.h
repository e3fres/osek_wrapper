/* Interrupt scenario (tests/scenarios/test_isr.c). */
#pragma once

/*          name        prio  type   sched  stack  autostart */
#define OS_TASKS(X) \
    X(TaskDriver,  1,    BASIC, FULL,  8192,  OS_AUTOSTART(OSDEFAULTAPPMODE)) \
    X(TaskMid,     3,    BASIC, FULL,  3072,  0) \
    X(TaskHigh,    5,    BASIC, FULL,  3072,  0)
