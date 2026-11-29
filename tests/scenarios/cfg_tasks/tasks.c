#include <string.h>

#include "os.h"
#include "os_internal.h"
#include "test_harness.h"
#include "unity.h"

TASK(TaskLow) { TerminateTask(); }
TASK(TaskHigh) { TerminateTask(); }
TASK(TaskNonPre) { TerminateTask(); }

void test_harness_check_config(void)
{
    TEST_ASSERT_EQUAL_INT(3, OS_NUM_TASKS);
    TEST_ASSERT_EQUAL_INT(2, OS_NUM_APPMODES);
    TEST_ASSERT_EQUAL_INT(0, OSDEFAULTAPPMODE);
    TEST_ASSERT_EQUAL_INT(1, ModeService);

    /* IDs follow the configuration order */
    TEST_ASSERT_EQUAL_INT(0, TaskLow);
    TEST_ASSERT_EQUAL_INT(1, TaskHigh);
    TEST_ASSERT_EQUAL_INT(2, TaskNonPre);

    const os_task_cfg_t *t = &os_task_cfg[TaskHigh];
    TEST_ASSERT_TRUE(t->entry == OS_TASK_TaskHigh);
    TEST_ASSERT_EQUAL_STRING("TaskHigh", t->name);
    TEST_ASSERT_EQUAL_UINT8(6, t->prio);
    TEST_ASSERT_EQUAL_UINT8(OS_TT_EXTENDED, t->type);
    TEST_ASSERT_EQUAL_UINT8(OS_SCHED_FULL, t->sched);
    TEST_ASSERT_EQUAL_UINT32(4096, t->stack_bytes);
    TEST_ASSERT_EQUAL_UINT32(0, t->autostart);

    t = &os_task_cfg[TaskNonPre];
    TEST_ASSERT_EQUAL_UINT8(OS_TT_BASIC, t->type);
    TEST_ASSERT_EQUAL_UINT8(OS_SCHED_NON, t->sched);
    TEST_ASSERT_EQUAL_UINT32((1u << OSDEFAULTAPPMODE) | (1u << ModeService), t->autostart);

    TEST_ASSERT_EQUAL_UINT32(1u << OSDEFAULTAPPMODE, os_task_cfg[TaskLow].autostart);
    TEST_ASSERT_NULL(os_task_cfg[OS_NUM_TASKS].entry); /* sentinel */
}
