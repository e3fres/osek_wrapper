/*
 * Phase 1 scenario: configuration, StartOS, StartupHook, ShutdownOS,
 * ShutdownHook, application modes, ErrorHook for misuse.
 *
 * Shared by the host tests (Bazel, FreeRTOS POSIX port) and the target test
 * app (ESP32-C6 board, ESP32-C3 in QEMU). The harness calls test_main() from
 * a FreeRTOS task; test_main() calls StartOS() and never returns. Checks that
 * need the OS to have run are executed from ShutdownHook, and the final
 * result line is printed there:
 *
 *   OSEK_TEST_RESULT: PASS | FAIL
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "os.h"
#include "os_internal.h"
#include "test_harness.h"
#include "unity.h"

#ifndef TEST_START_MODE
#define TEST_START_MODE OSDEFAULTAPPMODE
#endif

#define TEST_SHUTDOWN_CODE ((StatusType)(E_OS_SYS_FIRST + 5))

/* Recorded by hooks and the helper task, checked from ShutdownHook. */
static struct {
    int startup_calls;
    AppModeType mode_in_startup;
    os_level_t level_in_startup;
    bool started_in_startup;
    int shutdown_calls;
    StatusType shutdown_error;
    int error_calls;
    StatusType last_error;
    OSServiceIdType last_error_service;
    StatusType error_while_starting_twice;
    OSServiceIdType service_while_starting_twice;
    bool caller_deleted;
    bool start_os_returned;
} rec;

static TaskHandle_t s_init_task;
static int s_result = -1;

int test_harness_result(void)
{
    return s_result;
}

void setUp(void)
{
}

void tearDown(void)
{
}

/* ------------------------------------------------------------- hooks */

void StartupHook(void)
{
    rec.startup_calls++;
    rec.mode_in_startup = GetActiveApplicationMode();
    rec.level_in_startup = os_state.level;
    rec.started_in_startup = os_state.started;
}

void ErrorHook(StatusType Error)
{
    rec.error_calls++;
    rec.last_error = Error;
    rec.last_error_service = OSErrorGetServiceId();
}

/* ----------------------------------------------- checks before StartOS */

static void test_status_code_values(void)
{
    TEST_ASSERT_EQUAL_UINT8(0, E_OK);
    TEST_ASSERT_EQUAL_UINT8(1, E_OS_ACCESS);
    TEST_ASSERT_EQUAL_UINT8(2, E_OS_CALLEVEL);
    TEST_ASSERT_EQUAL_UINT8(3, E_OS_ID);
    TEST_ASSERT_EQUAL_UINT8(4, E_OS_LIMIT);
    TEST_ASSERT_EQUAL_UINT8(5, E_OS_NOFUNC);
    TEST_ASSERT_EQUAL_UINT8(6, E_OS_RESOURCE);
    TEST_ASSERT_EQUAL_UINT8(7, E_OS_STATE);
    TEST_ASSERT_EQUAL_UINT8(8, E_OS_VALUE);
    TEST_ASSERT_EQUAL_UINT8(3, SUSPENDED);
}

static void test_config_tables(void)
{
    test_harness_check_config(); /* config specific, see cfg_<name>/tasks.c */
}

static void test_priority_mapping(void)
{
    TEST_ASSERT_EQUAL_INT(CONFIG_OSEK_PRIO_BASE, OS_PRIO_TASK(0));
    TEST_ASSERT_EQUAL_INT(CONFIG_OSEK_PRIO_BASE + 1, OS_PRIO_CEILING(0));
    TEST_ASSERT_EQUAL_INT(CONFIG_OSEK_PRIO_BASE + 6, OS_PRIO_TASK(3));
    TEST_ASSERT_EQUAL_INT(CONFIG_OSEK_PRIO_BASE + 7, OS_PRIO_CEILING(3));
    /* A ceiling sits strictly between its task and the next priority. */
    for (int p = 0; p + 1 < CONFIG_OSEK_PRIO_LEVELS; p++) {
        TEST_ASSERT_GREATER_THAN_INT(OS_PRIO_TASK(p), OS_PRIO_CEILING(p));
        TEST_ASSERT_LESS_THAN_INT(OS_PRIO_TASK(p + 1), OS_PRIO_CEILING(p));
    }
    TEST_ASSERT_EQUAL_INT(OS_PRIO_CEILING(CONFIG_OSEK_PRIO_LEVELS - 1), OS_PRIO_SCHEDULER);
    TEST_ASSERT_LESS_THAN_INT(configMAX_PRIORITIES, OS_PRIO_SCHEDULER);
}

static void test_state_before_start(void)
{
    TEST_ASSERT_FALSE(os_state.started);
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_INIT, os_state.level);
    TEST_ASSERT_EQUAL_INT(0, rec.startup_calls);
}

/* --------------------------------------- checks run from ShutdownHook */

static void test_startup_hook_called_once(void)
{
    TEST_ASSERT_EQUAL_INT(1, rec.startup_calls);
    TEST_ASSERT_TRUE(rec.started_in_startup);
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_STARTUPHOOK, rec.level_in_startup);
}

static void test_active_application_mode(void)
{
    TEST_ASSERT_EQUAL_UINT8(TEST_START_MODE, rec.mode_in_startup);
    TEST_ASSERT_EQUAL_UINT8(TEST_START_MODE, GetActiveApplicationMode());
}

static void test_start_os_deleted_caller(void)
{
    TEST_ASSERT_TRUE(rec.caller_deleted);
    TEST_ASSERT_FALSE(rec.start_os_returned);
}

static void test_second_start_os_is_rejected(void)
{
    TEST_ASSERT_EQUAL_UINT8(E_OS_ACCESS, rec.error_while_starting_twice);
    TEST_ASSERT_EQUAL_INT(OSServiceId_StartOS, rec.service_while_starting_twice);
}

static void test_shutdown_hook_gets_error(void)
{
    TEST_ASSERT_EQUAL_INT(1, rec.shutdown_calls);
    TEST_ASSERT_EQUAL_UINT8(TEST_SHUTDOWN_CODE, rec.shutdown_error);
}

static void test_shutdown_os_not_allowed_in_shutdown_hook(void)
{
    int calls = rec.error_calls;
    ShutdownOS(E_OK); /* must return: wrong call level */
    TEST_ASSERT_EQUAL_INT(calls + 1, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ShutdownOS, rec.last_error_service);
    TEST_ASSERT_EQUAL_INT(1, rec.shutdown_calls);
}

void ShutdownHook(StatusType Error)
{
    rec.shutdown_calls++;
    rec.shutdown_error = Error;

    RUN_TEST(test_startup_hook_called_once);
    RUN_TEST(test_active_application_mode);
    RUN_TEST(test_start_os_deleted_caller);
    RUN_TEST(test_second_start_os_is_rejected);
    RUN_TEST(test_shutdown_hook_gets_error);
    RUN_TEST(test_shutdown_os_not_allowed_in_shutdown_hook);

    s_result = UNITY_END();
    printf("OSEK_TEST_RESULT: %s\n", s_result == 0 ? "PASS" : "FAIL");
    fflush(stdout);
}

/* ------------------------------------------------------- driver */

/* Plain FreeRTOS task (not an OSEK task): waits until StartOS has deleted
 * its caller, then exercises misuse and shuts the OS down. */
static void helper_task(void *arg)
{
    (void)arg;
    for (int i = 0; i < 100 && !rec.caller_deleted; i++) {
        vTaskDelay(1);
        rec.caller_deleted = eTaskGetState(s_init_task) == eDeleted;
    }

    int calls = rec.error_calls;
    StartOS(OSDEFAULTAPPMODE); /* already started: E_OS_ACCESS, returns */
    if (rec.error_calls == calls + 1) {
        rec.error_while_starting_twice = rec.last_error;
        rec.service_while_starting_twice = rec.last_error_service;
    }

    ShutdownOS(TEST_SHUTDOWN_CODE);
    vTaskDelete(NULL); /* not reached */
}

void test_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_status_code_values);
    RUN_TEST(test_config_tables);
    RUN_TEST(test_priority_mapping);
    RUN_TEST(test_state_before_start);

    s_init_task = xTaskGetCurrentTaskHandle();
    xTaskCreate(helper_task, "helper", TEST_HELPER_STACK, NULL, tskIDLE_PRIORITY + 1, NULL);

    StartOS(TEST_START_MODE);

    rec.start_os_returned = true; /* must not happen */
    printf("StartOS returned\nOSEK_TEST_RESULT: FAIL\n");
    for (;;) {
        vTaskDelay(1000);
    }
}
