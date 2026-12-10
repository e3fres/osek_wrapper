/* At most one TICK counter (the system counter) */
#define OS_COUNTERS(X) \
    X(C1, 0xFFFF, 1, 1, TICK) \
    X(C2, 0xFFFF, 1, 1, TICK)
