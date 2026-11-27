/* Interface between a test scenario, its configuration and the harness. */
#pragma once

#ifdef ESP_PLATFORM
#define TEST_HELPER_STACK 4096            /* bytes on ESP-IDF */
#else
#define TEST_HELPER_STACK (64 * 1024 / sizeof(StackType_t)) /* words; >= PTHREAD_STACK_MIN */
#endif

/* Scenario entry; called from a FreeRTOS task. Calls StartOS, never returns. */
void test_main(void);

/* Unity failure count after the scenario finished, -1 while running. */
int test_harness_result(void);

/* Provided by each configuration (cfg_<name>/tasks.c): checks its own tables. */
void test_harness_check_config(void);
