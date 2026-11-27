#include "os.h"
#include "os_internal.h"
#include "test_harness.h"
#include "unity.h"

void test_harness_check_config(void)
{
    TEST_ASSERT_EQUAL_INT(0, OS_NUM_TASKS);
    TEST_ASSERT_EQUAL_INT(1, OS_NUM_APPMODES);
    TEST_ASSERT_EQUAL_INT(0, OSDEFAULTAPPMODE);
    TEST_ASSERT_NULL(os_task_cfg[0].entry); /* only the sentinel */
}
