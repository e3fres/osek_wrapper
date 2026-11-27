/*
 * Host harness: runs a scenario on the FreeRTOS POSIX port. The scenario's
 * ShutdownOS ends the scheduler, so vTaskStartScheduler() returns here and
 * the Unity result becomes the process exit code.
 */
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "test_harness.h"

static void init_task(void *arg)
{
    (void)arg;
    test_main(); /* calls StartOS, never returns */
}

int main(void)
{
    static StackType_t stack[64 * 1024 / sizeof(StackType_t)];
    static StaticTask_t tcb;
    xTaskCreateStatic(init_task, "init", sizeof(stack) / sizeof(stack[0]), NULL,
                      tskIDLE_PRIORITY + 1, stack, &tcb);
    vTaskStartScheduler();

    int result = test_harness_result();
    if (result < 0) {
        printf("scenario did not finish\n");
        return 2;
    }
    return result == 0 ? 0 : 1;
}
