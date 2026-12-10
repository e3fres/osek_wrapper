/*
 * Phase 6 scenario: counters and alarms. The TICK counter SystemTimer
 * (FreeRTOS tick), the SOFT counter SoftCounter (max 9, mincycle 2,
 * IncrementCounter), the alarm services, the ACTIVATETASK and ALARMCALLBACK
 * actions, autostart alarms and overruns. Configuration: cfg_alarms.
 *
 * TaskDriver (prio 1, the lowest) runs the Unity tests. It waits for
 * SystemTimer ticks with vTaskDelay (a FreeRTOS call from an OSEK task:
 * test only). SoftCounter tests are fully deterministic. Values read
 * together with the counter are taken with interrupts suspended, so no
 * tick falls in between.
 *
 * SystemTimer is advanced in the FreeRTOS tick hook (on the host too), so
 * it moves in step with xTaskGetTickCount(). The tests wait for counter
 * values rather than FreeRTOS ticks.
 *
 * Host: the POSIX port's tick isn't real time (on a loaded machine a tick
 * can take hundreds of ms, and a woken task's thread may start after the
 * next tick). So a task may record the counter a tick after the expiry
 * that activated it; TASK_START_SLACK allows that on the host only. The
 * expiries themselves are checked exactly (callbacks run in the tick).
 *
 * Only the driver asserts; callbacks and workers record values.
 *
 *   OSEK_TEST_RESULT: PASS | FAIL     printed from ShutdownHook
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "os.h"
#include "os_internal.h"
#include "os_port.h"
#include "test_harness.h"
#include "unity.h"

static int s_result = -1;

int test_harness_result(void)
{
    return s_result;
}

/* ------------------------------------------------------------ trace */

/* No printf family: tr() is called from alarm callbacks (interrupt level). */
static char s_trace[128];

static void tr(const char *s)
{
    size_t n = strlen(s_trace);
    size_t len = strlen(s);
    if (n + len + 2 > sizeof(s_trace)) {
        return;
    }
    if (n != 0) {
        s_trace[n++] = ' ';
    }
    memcpy(s_trace + n, s, len + 1);
}

static TickType counter_value(CounterType c)
{
    return os_ccb[c].value;
}

/* Blocks until SystemTimer has reached `target` (wrap-safe). */
static bool wait_system_timer(TickType target)
{
    for (int i = 0; i < 1000; i++) {
        if ((int32_t)(counter_value(SystemTimer) - target) >= 0) {
            return true;
        }
        vTaskDelay(1);
    }
    return false;
}

#ifdef ESP_PLATFORM
#define TASK_START_SLACK 0 /* the task runs right after the tick interrupt */
#else
#define TASK_START_SLACK 2 /* see above */
#endif

/* ------------------------------------------------- recorded values */

static struct {
    int error_calls;
    StatusType last_error;
    OSServiceIdType last_service;
} rec;

void ErrorHook(StatusType Error)
{
    rec.error_calls++;
    rec.last_error = Error;
    rec.last_service = OSErrorGetServiceId();
}

/* AlarmAuto: autostarted, one-shot after 3 ticks. Not reset by setUp. */
static struct {
    volatile int count;
    volatile TickType value;
    volatile int level;
} cb_auto;

ALARMCALLBACK(CbAuto)
{
    cb_auto.count++;
    cb_auto.value = counter_value(SystemTimer);
    cb_auto.level = (int)os_state.level;
}

static struct {
    volatile int count;
    volatile TickType value;
} cb_tick;

ALARMCALLBACK(CbTick)
{
    cb_tick.count++;
    cb_tick.value = counter_value(SystemTimer);
}

#define MAX_RECORDS 16

static struct {
    int count;
    TickType value[MAX_RECORDS];
    bool try_services; /* call services that aren't allowed in a callback */
    int level;
    StatusType st[2];
} cb_soft;

ALARMCALLBACK(CbSoft)
{
    if (cb_soft.count < MAX_RECORDS) {
        cb_soft.value[cb_soft.count] = counter_value(SoftCounter);
    }
    cb_soft.count++;
    tr("C");
    if (cb_soft.try_services) {
        cb_soft.level = (int)os_state.level;
        cb_soft.st[0] = SetRelAlarm(AlarmSoftB, 5, 0);
        cb_soft.st[1] = IncrementCounter(SoftCounter);
    }
}

/* TaskA: activated by AlarmTickA, records the counter and FreeRTOS tick. */
static struct {
    volatile int count;
    TickType value[MAX_RECORDS];
    TickType_t rtos_tick[MAX_RECORDS];
} task_a;

TASK(TaskA)
{
    int i = task_a.count;
    if (i < MAX_RECORDS) {
        task_a.value[i] = counter_value(SystemTimer);
        task_a.rtos_tick[i] = xTaskGetTickCount();
    }
    task_a.count = i + 1;
    TerminateTask();
}

TASK(TaskB)
{
    tr("B");
    TerminateTask();
}

void setUp(void)
{
    s_trace[0] = '\0';
    rec.error_calls = 0;
    rec.last_error = E_OK;
    rec.last_service = OSServiceId_None;
    memset(&cb_tick, 0, sizeof(cb_tick));
    memset(&cb_soft, 0, sizeof(cb_soft));
    memset((void *)&task_a, 0, sizeof(task_a));
}

void tearDown(void)
{
    /* Leave no alarm armed for the next test. */
    for (AlarmType i = 0; i != OS_NUM_ALARMS; i++) {
        if (os_acb[i].armed) {
            (void)CancelAlarm(i);
        }
    }
}

static void inc_soft(int n)
{
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_UINT8(E_OK, IncrementCounter(SoftCounter));
    }
}

/* ------------------------------------------ tests before StartOS */

static void test_services_rejected_before_start_os(void)
{
    TickType t;
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, SetRelAlarm(AlarmSoftB, 1, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, SetAbsAlarm(AlarmSoftB, 1, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, CancelAlarm(AlarmSoftB));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, GetAlarm(AlarmSoftB, &t));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, IncrementCounter(SoftCounter));
    TEST_ASSERT_EQUAL_INT(5, rec.error_calls);
    TEST_ASSERT_EQUAL_INT(OSServiceId_IncrementCounter, rec.last_service);
}

/* --------------------------------------------- tests in TaskDriver */

static void test_autostart_alarm(void)
{
    TEST_ASSERT_TRUE(wait_system_timer(5));
    TickType t;
    TEST_ASSERT_EQUAL_INT(1, cb_auto.count);
    TEST_ASSERT_EQUAL_UINT32(3, cb_auto.value); /* SystemTimer starts at 0 in StartOS */
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_ALARMCALLBACK, cb_auto.level);
    TEST_ASSERT_EQUAL_UINT8(E_OS_NOFUNC, GetAlarm(AlarmAuto, &t)); /* one-shot: done */
}

static void test_alarm_base_and_constants(void)
{
    AlarmBaseType b;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarmBase(AlarmSoftB, &b));
    TEST_ASSERT_EQUAL_UINT32(9, b.maxallowedvalue);
    TEST_ASSERT_EQUAL_UINT32(1, b.ticksperbase);
    TEST_ASSERT_EQUAL_UINT32(2, b.mincycle);
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarmBase(AlarmTickA, &b));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, b.maxallowedvalue);
    TEST_ASSERT_EQUAL_UINT32(1, b.mincycle);

    TEST_ASSERT_EQUAL_UINT32(9, OSMAXALLOWEDVALUE_SoftCounter);
    TEST_ASSERT_EQUAL_UINT32(1, OSTICKSPERBASE_SoftCounter);
    TEST_ASSERT_EQUAL_UINT32(2, OSMINCYCLE_SoftCounter);
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, OSMAXALLOWEDVALUE_SystemTimer);
    /* system counter = the TICK counter */
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, OSMAXALLOWEDVALUE);
    TEST_ASSERT_EQUAL_UINT32(1, OSTICKSPERBASE);
    TEST_ASSERT_EQUAL_UINT32(1, OSMINCYCLE);
    TEST_ASSERT_EQUAL_UINT32(1000000000u / configTICK_RATE_HZ, OSTICKDURATION);
}

static void test_rel_alarm_one_shot(void)
{
    TickType t = 0;
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftB, 3, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftB, &t));
    TEST_ASSERT_EQUAL_UINT32(3, t);
    inc_soft(2);
    TEST_ASSERT_EQUAL_STRING("", s_trace);
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftB, &t));
    TEST_ASSERT_EQUAL_UINT32(1, t);
    inc_soft(1); /* TaskB (higher priority) runs before IncrementCounter returns */
    TEST_ASSERT_EQUAL_STRING("B", s_trace);
    TEST_ASSERT_EQUAL_UINT8(E_OS_NOFUNC, GetAlarm(AlarmSoftB, &t));
    inc_soft(5);
    TEST_ASSERT_EQUAL_STRING("B", s_trace);
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls); /* the NOFUNC above */
}

static void test_rel_alarm_cyclic_and_cancel(void)
{
    TickType v0 = counter_value(SoftCounter);
    TickType t = 0;
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftCb, 2, 3));
    inc_soft(11); /* expiries 2, 5, 8, 11 ticks after v0 (the counter wraps at 9) */
    TEST_ASSERT_EQUAL_INT(4, cb_soft.count);
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL_UINT32((v0 + 2 + 3 * i) % 10, cb_soft.value[i]);
    }
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftCb, &t));
    TEST_ASSERT_EQUAL_UINT32(3, t);
    TEST_ASSERT_EQUAL_UINT8(E_OK, CancelAlarm(AlarmSoftCb));
    TEST_ASSERT_EQUAL_UINT8(E_OS_NOFUNC, CancelAlarm(AlarmSoftCb));
    inc_soft(6);
    TEST_ASSERT_EQUAL_INT(4, cb_soft.count);
}

static void test_abs_alarm_and_wrap(void)
{
    TickType t = 0;
    TickType v = counter_value(SoftCounter);
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetAbsAlarm(AlarmSoftCb, (v + 2) % 10, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftCb, &t));
    TEST_ASSERT_EQUAL_UINT32(2, t);
    inc_soft(2);
    TEST_ASSERT_EQUAL_INT(1, cb_soft.count);
    TEST_ASSERT_EQUAL_UINT32((v + 2) % 10, cb_soft.value[0]);

    /* start = the current value: the next time the counter gets there,
     * after a full wrap (maxallowedvalue + 1 ticks) */
    v = counter_value(SoftCounter);
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetAbsAlarm(AlarmSoftCb, v, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftCb, &t));
    TEST_ASSERT_EQUAL_UINT32(10, t);
    inc_soft(9);
    TEST_ASSERT_EQUAL_INT(1, cb_soft.count);
    inc_soft(1);
    TEST_ASSERT_EQUAL_INT(2, cb_soft.count);
    TEST_ASSERT_EQUAL_UINT32(v, cb_soft.value[1]);

    /* start behind the counter: wraps */
    v = counter_value(SoftCounter);
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetAbsAlarm(AlarmSoftCb, (v + 9) % 10, 2));
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetAlarm(AlarmSoftCb, &t));
    TEST_ASSERT_EQUAL_UINT32(9, t);
    inc_soft(11); /* first at 9, then cyclic every 2: 9 and 11 */
    TEST_ASSERT_EQUAL_INT(4, cb_soft.count);
}

static void test_alarms_expiring_together(void)
{
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftB, 2, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftCb, 2, 0));
    inc_soft(2);
    /* Both actions run in the same IncrementCounter; TaskB (activated
     * first) runs only after the callback, when the counter is done. */
    TEST_ASSERT_EQUAL_INT(1, cb_soft.count);
    TEST_ASSERT_EQUAL_STRING("C B", s_trace);
}

static void test_alarm_errors(void)
{
    TickType t;
    AlarmBaseType b;
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftB, 3, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_STATE, SetRelAlarm(AlarmSoftB, 3, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_STATE, SetAbsAlarm(AlarmSoftB, 3, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OK, CancelAlarm(AlarmSoftB));

    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, SetRelAlarm(OS_NUM_ALARMS, 1, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, SetAbsAlarm(OS_NUM_ALARMS, 1, 0));
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, CancelAlarm(OS_NUM_ALARMS));
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, GetAlarm(OS_NUM_ALARMS, &t));
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, GetAlarmBase(OS_NUM_ALARMS, &b));

    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetRelAlarm(AlarmSoftB, 0, 0));   /* increment 0 */
    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetRelAlarm(AlarmSoftB, 10, 0));  /* > max */
    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetRelAlarm(AlarmSoftB, 1, 1));   /* < mincycle */
    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetRelAlarm(AlarmSoftB, 1, 10));  /* > max */
    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetAbsAlarm(AlarmSoftB, 10, 0));  /* start > max */
    TEST_ASSERT_EQUAL_UINT8(E_OS_VALUE, SetAbsAlarm(AlarmSoftB, 0, 1));   /* < mincycle */
    TEST_ASSERT_EQUAL_UINT8(E_OS_NOFUNC, GetAlarm(AlarmSoftB, &t));       /* none armed */
    TEST_ASSERT_EQUAL_UINT8(E_OS_NOFUNC, CancelAlarm(AlarmSoftB));
    TEST_ASSERT_EQUAL_INT(OSServiceId_CancelAlarm, rec.last_service);

    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, IncrementCounter(SystemTimer)); /* not SOFT */
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, IncrementCounter(OS_NUM_COUNTERS));
    TEST_ASSERT_EQUAL_INT(OSServiceId_IncrementCounter, rec.last_service);

    SuspendAllInterrupts();
    StatusType st = IncrementCounter(SoftCounter);
    ResumeAllInterrupts();
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, st);

    TEST_ASSERT_EQUAL_INT(18, rec.error_calls);
    TEST_ASSERT_EQUAL_STRING("", s_trace);
}

static void test_soft_alarm_overrun_is_limit(void)
{
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftDrv, 1, 0));
    inc_soft(1); /* activates TaskDriver, which is running */
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);
}

static void test_alarm_callback_call_level(void)
{
    cb_soft.try_services = true;
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmSoftCb, 1, 0));
    inc_soft(1);
    TEST_ASSERT_EQUAL_INT(1, cb_soft.count);
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_ALARMCALLBACK, cb_soft.level);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, cb_soft.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, cb_soft.st[1]);
    TEST_ASSERT_EQUAL_INT(2, rec.error_calls);
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_TASK, os_state.level);
}

static void test_isr1_alarm_services_rejected(void)
{
#ifdef ESP_PLATFORM
    TEST_IGNORE_MESSAGE("category 1 ISR tested in the isr scenario");
#else
    os_port_isr_enter(); /* a category 1 ISR */
    StatusType st0 = SetRelAlarm(AlarmSoftB, 1, 0);
    StatusType st1 = IncrementCounter(SoftCounter);
    os_port_isr_exit();
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, st0);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, st1);
#endif
}

/* ------------------------------------------- SystemTimer (FreeRTOS tick) */

static void test_system_counter_follows_rtos_tick(void)
{
    SuspendAllInterrupts();
    TickType c0 = counter_value(SystemTimer);
    TickType_t t0 = xTaskGetTickCount();
    ResumeAllInterrupts();
    vTaskDelay(20);
    SuspendAllInterrupts();
    TickType c1 = counter_value(SystemTimer);
    TickType_t t1 = xTaskGetTickCount();
    ResumeAllInterrupts();
    /* one counter tick per FreeRTOS tick */
    TEST_ASSERT_EQUAL_UINT32(t1 - t0, c1 - c0);
    TEST_ASSERT_TRUE(c1 - c0 >= 20);
}

static void test_system_timer_one_shot_exact(void)
{
    SuspendAllInterrupts();
    TickType v0 = counter_value(SystemTimer);
    StatusType st = SetRelAlarm(AlarmTickCb, 5, 0);
    ResumeAllInterrupts();
    TEST_ASSERT_EQUAL_UINT8(E_OK, st);
    TEST_ASSERT_TRUE(wait_system_timer(v0 + 8));
    TEST_ASSERT_EQUAL_INT(1, cb_tick.count);
    TEST_ASSERT_EQUAL_UINT32(v0 + 5, cb_tick.value);
}

static void test_system_timer_cyclic_activation(void)
{
    SuspendAllInterrupts();
    TickType v0 = counter_value(SystemTimer);
    TickType_t t0 = xTaskGetTickCount();
    StatusType st = SetRelAlarm(AlarmTickA, 2, 2);
    ResumeAllInterrupts();
    TEST_ASSERT_EQUAL_UINT8(E_OK, st);
    TEST_ASSERT_TRUE(wait_system_timer(v0 + 13)); /* expiries at v0 + 2, 4, ... 12 */
    TEST_ASSERT_EQUAL_UINT8(E_OK, CancelAlarm(AlarmTickA));

    TEST_ASSERT_EQUAL_INT(6, task_a.count);
    for (int i = 0; i < 6; i++) {
        /* The task starts in the tick of its expiry (target: exact) ... */
        TickType late = task_a.value[i] - (v0 + 2 * (i + 1));
        TEST_ASSERT_TRUE_MESSAGE(late <= TASK_START_SLACK, "TaskA started late");
        /* ... and the FreeRTOS tick agrees: period within one tick */
        TEST_ASSERT_UINT32_WITHIN(1 + TASK_START_SLACK, 2 * (i + 1), task_a.rtos_tick[i] - t0);
    }
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void test_system_timer_overrun_is_limit(void)
{
    TickType v0 = counter_value(SystemTimer);
    TEST_ASSERT_EQUAL_UINT8(E_OK, SetRelAlarm(AlarmTickDrv, 1, 0));
    /* TaskDriver is still active (blocked in vTaskDelay) when it expires */
    TEST_ASSERT_TRUE(wait_system_timer(v0 + 3));
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);
}

/* ------------------------------------------------------------ driver */

TASK(TaskDriver)
{
    RUN_TEST(test_autostart_alarm);
    RUN_TEST(test_alarm_base_and_constants);
    RUN_TEST(test_rel_alarm_one_shot);
    RUN_TEST(test_rel_alarm_cyclic_and_cancel);
    RUN_TEST(test_abs_alarm_and_wrap);
    RUN_TEST(test_alarms_expiring_together);
    RUN_TEST(test_alarm_errors);
    RUN_TEST(test_soft_alarm_overrun_is_limit);
    RUN_TEST(test_alarm_callback_call_level);
    RUN_TEST(test_isr1_alarm_services_rejected);
    RUN_TEST(test_system_counter_follows_rtos_tick);
    RUN_TEST(test_system_timer_one_shot_exact);
    RUN_TEST(test_system_timer_cyclic_activation);
    RUN_TEST(test_system_timer_overrun_is_limit);

    ShutdownOS(E_OK);
}

void ShutdownHook(StatusType Error)
{
    (void)Error;
    s_result = UNITY_END();
    printf("OSEK_TEST_RESULT: %s\n", s_result == 0 ? "PASS" : "FAIL");
    fflush(stdout);
}

void test_main(void)
{
    UNITY_BEGIN();
    setUp();
    RUN_TEST(test_services_rejected_before_start_os);
    setUp();
    StartOS(OSDEFAULTAPPMODE);

    printf("StartOS returned\nOSEK_TEST_RESULT: FAIL\n");
    for (;;) {
        vTaskDelay(1000);
    }
}
