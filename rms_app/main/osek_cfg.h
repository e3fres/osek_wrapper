/*
 * Rate monotonic priority assignment: the shorter the period, the higher the
 * priority. All tasks autostart (release at t = 0); the 1.25 ms tick ISR
 * releases them afterwards (rms_main.c).
 */
#pragma once

/*          name        prio  type   sched  stack  autostart          period */
#define OS_TASKS(X) \
    X(Task1250us,  6,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /*  1.25 ms */ \
    X(Task2500us,  5,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /*  2.5 ms  */ \
    X(Task5ms,     4,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /*  5 ms    */ \
    X(Task10ms,    3,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /* 10 ms    */ \
    X(Task20ms,    2,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /* 20 ms    */ \
    X(Task40ms,    1,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /* 40 ms    */ \
    X(Task80ms,    0,    BASIC, FULL,  3072,  OS_AUTOSTART(OSDEFAULTAPPMODE)) /* 80 ms    */
