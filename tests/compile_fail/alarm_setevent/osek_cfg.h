/* SETEVENT alarms need events (phase 4) */
#define OS_TASKS(X) X(T1, 1, EXTENDED, FULL, 2048, 0)
#define OS_COUNTERS(X) X(SystemTimer, 0xFFFFFFFF, 1, 1, TICK)
#define OS_ALARMS(X) X(A1, SystemTimer, SETEVENT, T1, 1, 0, 0, 0)
