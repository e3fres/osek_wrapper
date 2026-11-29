/*
 * Phase 2 scenario: BCC1 task management. ActivateTask, TerminateTask,
 * ChainTask, Schedule, GetTaskID, GetTaskState, preemptive and
 * non-preemptive scheduling, priority mapping, Pre/PostTaskHook.
 * Configuration: cfg_bcc1.
 *
 * TaskDriver (prio 1, the lowest) runs the Unity tests. Each test sets
 * the bodies of the worker tasks, activates them and checks the recorded
 * trace. Every worker has a higher priority than the driver, so all of
 * their work is done when the driver's ActivateTask returns. Only the
 * driver asserts: a Unity failure longjmps, which must stay on the
 * driver's own stack.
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

static char s_trace[256];
static bool s_hook_trace; /* record Pre/PostTaskHook in the trace */

static void tr(const char *s)
{
    size_t n = strlen(s_trace);
    snprintf(s_trace + n, sizeof(s_trace) - n, "%s%s", n ? " " : "", s);
}

static const char *task_name(TaskType id)
{
    return id < OS_NUM_TASKS ? os_task_cfg[id].name : "?";
}

/* ---------------------------------------------- per-test worker bodies */

typedef void (*body_fn)(void);

static body_fn s_body_non, s_body_b, s_body_c;
static bool s_skip_terminate; /* TaskB returns without TerminateTask */

static void nothing(void)
{
}

/* Values recorded by workers, checked by the driver. */
static struct {
    StatusType st[4];
    TaskStateType state[4];
    TaskType id;
    unsigned prio;
    int count;
} w;

static struct {
    int error_calls;
    StatusType last_error;
    OSServiceIdType last_service;
    int pre_calls, post_calls;
    TaskType pre_id;
} rec;

void setUp(void)
{
    s_trace[0] = '\0';
    s_hook_trace = false;
    s_body_non = s_body_b = s_body_c = nothing;
    s_skip_terminate = false;
    memset(&w, 0, sizeof(w));
    w.id = 0xEE;
    rec.error_calls = 0;
    rec.last_error = E_OK;
    rec.last_service = OSServiceId_None;
    rec.pre_calls = rec.post_calls = 0;
    rec.pre_id = 0xEE;
}

void tearDown(void)
{
}

/* ------------------------------------------------------------- hooks */

static struct {
    bool startup_hook_ran;
    bool auto_saw_startup_hook;
    char trace_at_driver_start[sizeof(s_trace)];
} boot;

void StartupHook(void)
{
    boot.startup_hook_ran = true;
}

void ErrorHook(StatusType Error)
{
    rec.error_calls++;
    rec.last_error = Error;
    rec.last_service = OSErrorGetServiceId();
}

void PreTaskHook(void)
{
    TaskType id;
    GetTaskID(&id);
    rec.pre_calls++;
    rec.pre_id = id;
    if (s_hook_trace) {
        char buf[24];
        snprintf(buf, sizeof(buf), "pre:%s", task_name(id));
        tr(buf);
    }
}

void PostTaskHook(void)
{
    TaskType id;
    GetTaskID(&id);
    rec.post_calls++;
    if (s_hook_trace) {
        char buf[24];
        snprintf(buf, sizeof(buf), "post:%s", task_name(id));
        tr(buf);
    }
}

/* ------------------------------------------------------------- tasks */

TASK(TaskAuto)
{
    /* Autostarts together with TaskDriver; has the higher priority. */
    boot.auto_saw_startup_hook = boot.startup_hook_ran;
    tr("Auto");
    TerminateTask();
}

TASK(TaskNon)
{
    s_body_non();
    TerminateTask();
}

TASK(TaskB)
{
    s_body_b();
    if (!s_skip_terminate) {
        TerminateTask();
    }
}

TASK(TaskC)
{
    s_body_c();
    TerminateTask();
}

/* ------------------------------------------ tests before StartOS */

static void test_services_rejected_before_start_os(void)
{
    TaskType id = 0;
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, ActivateTask(TaskB));
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, TerminateTask());
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, ChainTask(TaskB));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, Schedule());
    TEST_ASSERT_EQUAL_INT(OSServiceId_Schedule, rec.last_service);
    TEST_ASSERT_EQUAL_INT(4, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskID(&id));
    TEST_ASSERT_EQUAL_UINT8(INVALID_TASK, id);
}

/* --------------------------------------------- tests in TaskDriver */

static void test_autostart_highest_first(void)
{
    TEST_ASSERT_TRUE(boot.auto_saw_startup_hook);
    TEST_ASSERT_EQUAL_STRING("Auto", boot.trace_at_driver_start);
    TaskStateType s;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskState(TaskAuto, &s));
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, s);
}

static void test_driver_identity_and_priority(void)
{
    TaskType id;
    TaskStateType s;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskID(&id));
    TEST_ASSERT_EQUAL_UINT8(TaskDriver, id);
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskState(TaskDriver, &s));
    TEST_ASSERT_EQUAL_UINT8(RUNNING, s);
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_TASK(1), uxTaskPriorityGet(NULL));
    /* Suspended tasks wait at their own priority. */
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_TASK(2), os_port_get_priority(TaskNon));
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_TASK(5), os_port_get_priority(TaskC));
}

static void c_trace(void)
{
    tr("C");
}

static void test_activate_higher_preempts(void)
{
    s_body_c = c_trace;
    tr("D1");
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    tr("D2");
    TEST_ASSERT_EQUAL_STRING("D1 C D2", s_trace);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void b_trace(void)
{
    tr("B");
}

static void c_activates_b(void)
{
    tr("C1");
    w.st[0] = ActivateTask(TaskB);
    tr("C2");
}

static void test_activate_lower_runs_later(void)
{
    s_body_c = c_activates_b;
    s_body_b = b_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_STRING("C1 C2 B", s_trace);
}

static void c_activates_twice(void)
{
    w.st[0] = ActivateTask(TaskC); /* itself, RUNNING */
    w.st[1] = ActivateTask(TaskB); /* SUSPENDED -> READY */
    w.st[2] = ActivateTask(TaskB); /* READY: no second activation */
    GetTaskState(TaskB, &w.state[0]);
}

static void test_activate_not_suspended_is_limit(void)
{
    s_body_c = c_activates_twice;
    s_body_b = b_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[1]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, w.st[2]);
    TEST_ASSERT_EQUAL_UINT8(READY, w.state[0]);
    TEST_ASSERT_EQUAL_STRING("B", s_trace); /* B ran once */
    TEST_ASSERT_EQUAL_INT(2, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);

    /* The running driver itself */
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, ActivateTask(TaskDriver));
}

static void test_activate_invalid_id(void)
{
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, ActivateTask(OS_NUM_TASKS));
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, ActivateTask(INVALID_TASK));
    TEST_ASSERT_EQUAL_INT(2, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);
}

static void c_reads_states(void)
{
    GetTaskID(&w.id);
    GetTaskState(TaskC, &w.state[0]);
    GetTaskState(TaskDriver, &w.state[1]);
    GetTaskState(TaskB, &w.state[2]);
    w.prio = uxTaskPriorityGet(NULL);
}

static void test_get_task_id_and_state_in_task(void)
{
    s_body_c = c_reads_states;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_UINT8(TaskC, w.id);
    TEST_ASSERT_EQUAL_UINT8(RUNNING, w.state[0]);
    TEST_ASSERT_EQUAL_UINT8(READY, w.state[1]); /* preempted by C */
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, w.state[2]);
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_TASK(5), w.prio);

    TaskStateType s;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskState(TaskC, &s));
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, s);
}

static void test_get_task_state_invalid_id(void)
{
    TaskStateType s = 0x55;
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, GetTaskState(OS_NUM_TASKS, &s));
    TEST_ASSERT_EQUAL_UINT8(0x55, s);
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
    TEST_ASSERT_EQUAL_INT(OSServiceId_GetTaskState, rec.last_service);
}

static void c_counts(void)
{
    w.count++;
}

static void test_reactivation_after_terminate(void)
{
    s_body_c = c_counts;
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    }
    TEST_ASSERT_EQUAL_INT(3, w.count);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void c_chains_b(void)
{
    tr("C");
    w.st[0] = ChainTask(TaskB);
    tr("not reached");
}

static void b_reads_c_state(void)
{
    tr("B");
    GetTaskState(TaskC, &w.state[0]);
}

static void test_chain_to_lower(void)
{
    s_body_c = c_chains_b;
    s_body_b = b_reads_c_state;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_STRING("C B", s_trace);
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, w.state[0]);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void b_chains_c(void)
{
    tr("B");
    ChainTask(TaskC);
    tr("not reached");
}

static void c_reads_b_state(void)
{
    tr("C");
    GetTaskState(TaskB, &w.state[0]);
}

static void test_chain_to_higher_waits_for_caller_end(void)
{
    /* C is woken only after B has terminated, so it sees B SUSPENDED. */
    s_body_b = b_chains_c;
    s_body_c = c_reads_b_state;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskB));
    TEST_ASSERT_EQUAL_STRING("B C", s_trace);
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, w.state[0]);
}

static void c_chains_self(void)
{
    tr("C");
    if (++w.count < 3) {
        ChainTask(TaskC);
    }
}

static void test_chain_to_self(void)
{
    s_body_c = c_chains_self;
    s_hook_trace = true;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_STRING("pre:TaskC C post:TaskC pre:TaskC C post:TaskC pre:TaskC C post:TaskC",
                             s_trace);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
    TaskStateType s;
    GetTaskState(TaskC, &s);
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, s);
}

static void c_chains_ready_b(void)
{
    ActivateTask(TaskB);
    w.st[0] = ChainTask(TaskB); /* B is READY */
    tr("C");
    w.st[1] = ChainTask(OS_NUM_TASKS);
    w.count = rec.error_calls;
}

static void test_chain_errors_return_to_caller(void)
{
    s_body_c = c_chains_ready_b;
    s_body_b = b_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_ID, w.st[1]);
    TEST_ASSERT_EQUAL_STRING("C B", s_trace);
    TEST_ASSERT_EQUAL_INT(2, w.count);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ChainTask, rec.last_service);
}

static void test_missing_terminate_task(void)
{
    s_body_b = b_trace;
    s_skip_terminate = true;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskB));
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_MISSINGEND, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_TerminateTask, rec.last_service);
    TEST_ASSERT_EQUAL_INT(1, rec.post_calls);

    /* Terminated normally otherwise: it can run again. */
    s_skip_terminate = false;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskB));
    TEST_ASSERT_EQUAL_STRING("B B", s_trace);
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
}

static void non_activates_c(void)
{
    tr("N1");
    ActivateTask(TaskC);
    tr("N2");
    w.prio = uxTaskPriorityGet(NULL);
}

static void test_non_preemptive_task_is_not_preempted(void)
{
    s_body_non = non_activates_c;
    s_body_c = c_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskNon));
    TEST_ASSERT_EQUAL_STRING("N1 N2 C", s_trace);
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_SCHEDULER, w.prio);
    /* Back at its own priority once terminated */
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_TASK(2), os_port_get_priority(TaskNon));
}

static void non_schedules(void)
{
    tr("N1");
    ActivateTask(TaskB);
    ActivateTask(TaskC);
    tr("N2");
    w.st[0] = Schedule(); /* C, then B run here */
    tr("N3");
    w.prio = uxTaskPriorityGet(NULL);
}

static void test_schedule_in_non_preemptive_task(void)
{
    s_body_non = non_schedules;
    s_body_b = b_trace;
    s_body_c = c_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskNon));
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_STRING("N1 N2 C B N3", s_trace);
    TEST_ASSERT_EQUAL_UINT(OS_PRIO_SCHEDULER, w.prio);
}

static void c_schedules(void)
{
    tr("C1");
    ActivateTask(TaskB);
    w.st[0] = Schedule(); /* preemptive: no effect */
    tr("C2");
}

static void test_schedule_in_preemptive_task_is_noop(void)
{
    s_body_c = c_schedules;
    s_body_b = b_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_STRING("C1 C2 B", s_trace);
    TEST_ASSERT_EQUAL_UINT8(E_OK, Schedule()); /* driver too */
}

static void c_activates_non_and_b(void)
{
    tr("C1");
    ActivateTask(TaskNon);
    ActivateTask(TaskB);
    tr("C2");
}

static void non_activates_b_ready(void)
{
    tr("N");
}

static void test_ready_tasks_run_by_priority(void)
{
    /* After C: B (3) before Non (2), then the driver (1). */
    s_body_c = c_activates_non_and_b;
    s_body_non = non_activates_b_ready;
    s_body_b = b_trace;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    tr("D");
    TEST_ASSERT_EQUAL_STRING("C1 C2 B N D", s_trace);
}

static void test_pre_post_task_hooks(void)
{
    s_body_c = c_trace;
    s_hook_trace = true;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskC));
    TEST_ASSERT_EQUAL_STRING("pre:TaskC C post:TaskC", s_trace);
    TEST_ASSERT_EQUAL_UINT8(TaskC, rec.pre_id);
    TEST_ASSERT_EQUAL_INT(1, rec.pre_calls);
    TEST_ASSERT_EQUAL_INT(1, rec.post_calls);
}

TASK(TaskDriver)
{
    snprintf(boot.trace_at_driver_start, sizeof(boot.trace_at_driver_start), "%s", s_trace);

    RUN_TEST(test_autostart_highest_first);
    RUN_TEST(test_driver_identity_and_priority);
    RUN_TEST(test_activate_higher_preempts);
    RUN_TEST(test_activate_lower_runs_later);
    RUN_TEST(test_activate_not_suspended_is_limit);
    RUN_TEST(test_activate_invalid_id);
    RUN_TEST(test_get_task_id_and_state_in_task);
    RUN_TEST(test_get_task_state_invalid_id);
    RUN_TEST(test_reactivation_after_terminate);
    RUN_TEST(test_chain_to_lower);
    RUN_TEST(test_chain_to_higher_waits_for_caller_end);
    RUN_TEST(test_chain_to_self);
    RUN_TEST(test_chain_errors_return_to_caller);
    RUN_TEST(test_missing_terminate_task);
    RUN_TEST(test_non_preemptive_task_is_not_preempted);
    RUN_TEST(test_schedule_in_non_preemptive_task);
    RUN_TEST(test_schedule_in_preemptive_task_is_noop);
    RUN_TEST(test_ready_tasks_run_by_priority);
    RUN_TEST(test_pre_post_task_hooks);

    ShutdownOS(E_OK);
}

void ShutdownHook(StatusType Error)
{
    (void)Error;
    s_result = UNITY_END();
    printf("OSEK_TEST_RESULT: %s\n", s_result == 0 ? "PASS" : "FAIL");
    fflush(stdout);
}

/* ------------------------------------------------------- driver */

void test_main(void)
{
    UNITY_BEGIN();
    setUp();
    RUN_TEST(test_services_rejected_before_start_os);
    setUp(); /* clear what the pre-start test recorded */
    StartOS(OSDEFAULTAPPMODE);

    printf("StartOS returned\nOSEK_TEST_RESULT: FAIL\n");
    for (;;) {
        vTaskDelay(1000);
    }
}
