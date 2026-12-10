/* Counter and alarm scenario (tests/scenarios/test_alarms.c). */
#pragma once

/*          name        prio  type   sched  stack  autostart */
#define OS_TASKS(X) \
    X(TaskDriver,  1,    BASIC, FULL,  8192,  OS_AUTOSTART(OSDEFAULTAPPMODE)) \
    X(TaskA,       3,    BASIC, FULL,  3072,  0) \
    X(TaskB,       5,    BASIC, FULL,  3072,  0)

/*            name         maxallowedvalue  ticksperbase  mincycle  type */
#define OS_COUNTERS(X) \
    X(SystemTimer, 0xFFFFFFFF,      1,            1,        TICK) \
    X(SoftCounter, 9,               1,            2,        SOFT)

/*          name          counter      action         target      event  autostart                       alarmtime  cycletime */
#define OS_ALARMS(X) \
    X(AlarmAuto,    SystemTimer, ALARMCALLBACK, CbAuto,     0,     OS_AUTOSTART(OSDEFAULTAPPMODE), 3,         0) \
    X(AlarmTickA,   SystemTimer, ACTIVATETASK,  TaskA,      0,     0,                              0,         0) \
    X(AlarmTickCb,  SystemTimer, ALARMCALLBACK, CbTick,     0,     0,                              0,         0) \
    X(AlarmTickDrv, SystemTimer, ACTIVATETASK,  TaskDriver, 0,     0,                              0,         0) \
    X(AlarmSoftB,   SoftCounter, ACTIVATETASK,  TaskB,      0,     0,                              0,         0) \
    X(AlarmSoftCb,  SoftCounter, ALARMCALLBACK, CbSoft,     0,     0,                              0,         0) \
    X(AlarmSoftDrv, SoftCounter, ACTIVATETASK,  TaskDriver, 0,     0,                              0,         0)
