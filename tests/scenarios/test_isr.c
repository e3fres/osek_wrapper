/*
 * Phase 5 scenario: interrupts. Category 2 ISRs (ISR(x) wrapper), category 1
 * ISRs, the interrupt services (Disable/Enable, Suspend/Resume All and OS)
 * and the call-level checks. Configuration: cfg_isr.
 *
 * TaskDriver (prio 1, the lowest) runs the Unity tests and raises the test
 * interrupt:
 *   - host:   no interrupts on the POSIX port; the driver calls the ISR, and
 *             os_port_isr_enter/exit make it behave like one (plan §3.6)
 *   - target: a gptimer alarm interrupt, 50 us after arming; the driver
 *             waits for it. The category 2 ISR is called from the gptimer
 *             callback, the category 1 body runs in the callback directly.
 * Tests that need real interrupt masking or a GPIO are target only (GPIO:
 * ESP32-C6 board only, QEMU has no GPIO stimulus); the host ignores them.
 *
 * Only the driver asserts; ISRs and workers record values.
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

#ifdef ESP_PLATFORM
#include "driver/gptimer.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#if CONFIG_IDF_TARGET_ESP32C6
#include "driver/gpio.h"
#define TEST_HAVE_GPIO 1
/* Driven as output and read back as input: no wiring needed. Free on the
 * SparkFun Thing Plus ESP32-C6 and the ESP32-C6-DevKitC-1. */
#ifndef TEST_GPIO_NUM
#define TEST_GPIO_NUM 5
#endif
#endif
#endif
#ifndef TEST_HAVE_GPIO
#define TEST_HAVE_GPIO 0
#endif

static int s_result = -1;

int test_harness_result(void)
{
    return s_result;
}

/* ------------------------------------------------------------ trace */

/* No printf family: tr() is called from ISRs. */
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

/* ------------------------------------------------- recorded values */

static struct {
    StatusType st[4];
    TaskType id;
    TaskStateType state;
    int level;
    unsigned isr2_nesting;
    unsigned all_nesting;
    unsigned os_nesting;
    bool in_isr;
} w;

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

/* --------------------------------------------------- test interrupt */

typedef enum { KIND_ISR2, KIND_ISR1 } isr_kind_t;

static void (*volatile s_isr_body)(void);
static volatile unsigned s_isr_count;

static void isr_dispatch(void)
{
    s_isr_count++;
    if (s_isr_body != NULL) {
        s_isr_body();
    }
}

ISR(TestIsr)
{
    isr_dispatch();
}

#ifdef ESP_PLATFORM

static gptimer_handle_t s_timer;
static volatile isr_kind_t s_kind;

static bool on_alarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *ctx)
{
    (void)timer;
    (void)edata;
    (void)ctx;
    if (s_kind == KIND_ISR2) {
        OS_ISR_TestIsr(NULL);
    } else {
        isr_dispatch(); /* category 1: a plain ESP-IDF interrupt handler */
    }
    return false; /* ActivateTask already requested the switch */
}

static void timer_init(void)
{
    const gptimer_config_t cfg = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&cfg, &s_timer));
    const gptimer_event_callbacks_t cbs = {.on_alarm = on_alarm};
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(s_timer, &cbs, NULL));
    ESP_ERROR_CHECK(gptimer_enable(s_timer));
    ESP_ERROR_CHECK(gptimer_start(s_timer)); /* free running, alarm armed per test */
}

/* One-shot alarm `delay_us` from now. */
static void isr_arm(isr_kind_t kind, uint32_t delay_us)
{
    s_kind = kind;
    uint64_t now = 0;
    ESP_ERROR_CHECK(gptimer_get_raw_count(s_timer, &now));
    const gptimer_alarm_config_t alarm = {.alarm_count = now + delay_us};
    ESP_ERROR_CHECK(gptimer_set_alarm_action(s_timer, &alarm));
}

static void busy_us(uint32_t us)
{
    int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < us) {
    }
}

/* Waits (busy) until the interrupt has run. */
static bool isr_wait(unsigned count_before)
{
    int64_t t0 = esp_timer_get_time();
    while (s_isr_count == count_before) {
        if (esp_timer_get_time() - t0 > 100000) {
            return false;
        }
    }
    return true;
}

/* Raises the test interrupt and returns once it (and any task it woke
 * with a higher priority than the driver) has run. */
static bool isr_raise(isr_kind_t kind)
{
    unsigned before = s_isr_count;
    isr_arm(kind, 50);
    return isr_wait(before);
}

#else /* host */

static bool isr_raise(isr_kind_t kind)
{
    if (kind == KIND_ISR2) {
        OS_ISR_TestIsr(NULL);
    } else {
        os_port_isr_enter();
        isr_dispatch();
        os_port_isr_exit();
    }
    return true;
}

#endif

/* ------------------------------------------------------------- tasks */

static bool s_mid_mask_and_return; /* TaskMid ends with interrupts suspended */

TASK(TaskMid)
{
    tr("M");
    if (s_mid_mask_and_return) {
        SuspendAllInterrupts();
        return; /* no TerminateTask either */
    }
    TerminateTask();
}

TASK(TaskHigh)
{
    tr("H");
    TerminateTask();
}

void setUp(void)
{
    s_trace[0] = '\0';
    s_isr_body = NULL;
    s_mid_mask_and_return = false;
    memset(&w, 0, sizeof(w));
    w.id = 0xEE;
    w.level = -1;
    rec.error_calls = 0;
    rec.last_error = E_OK;
    rec.last_service = OSServiceId_None;
}

void tearDown(void)
{
}

static void assert_interrupts_unlocked(void)
{
    TEST_ASSERT_FALSE(os_int_locked());
    TEST_ASSERT_EQUAL_UINT(0, os_state.int_all_nesting);
    TEST_ASSERT_EQUAL_UINT(0, os_state.int_os_nesting);
    TEST_ASSERT_FALSE(os_state.int_all_disabled);
}

/* ------------------------------------------------ category 2 ISRs */

static void body_activate_high(void)
{
    tr("I1");
    w.st[0] = ActivateTask(TaskHigh);
    tr("I2");
}

static void test_isr2_activates_task_after_isr_returns(void)
{
    s_isr_body = body_activate_high;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    tr("D");
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_STRING("I1 I2 H D", s_trace);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void body_activate_mid_then_high(void)
{
    w.st[0] = ActivateTask(TaskMid);
    w.st[1] = ActivateTask(TaskHigh);
    tr("I");
}

static void test_isr2_highest_woken_task_runs_first(void)
{
    s_isr_body = body_activate_mid_then_high;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    tr("D");
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[1]);
    TEST_ASSERT_EQUAL_STRING("I H M D", s_trace);
}

static void body_context(void)
{
    w.level = (int)os_state.level;
    w.isr2_nesting = os_state.isr2_nesting;
    w.in_isr = os_port_in_isr();
    w.st[0] = GetTaskID(&w.id);
    w.st[1] = GetTaskState(TaskDriver, &w.state);
}

static void test_isr2_context(void)
{
    s_isr_body = body_context;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_ISR2, w.level);
    TEST_ASSERT_EQUAL_UINT(1, w.isr2_nesting);
    TEST_ASSERT_TRUE(w.in_isr);
    /* GetTaskID in an ISR: the interrupted task */
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(TaskDriver, w.id);
    TEST_ASSERT_EQUAL_UINT8(E_OK, w.st[1]);
    TEST_ASSERT_EQUAL_UINT8(RUNNING, w.state);
    /* back at task level */
    TEST_ASSERT_EQUAL_INT(OS_LEVEL_TASK, os_state.level);
    TEST_ASSERT_EQUAL_UINT(0, os_state.isr2_nesting);
    TEST_ASSERT_FALSE(os_port_in_isr());
}

static void body_task_level_services(void)
{
    w.st[0] = TerminateTask();
    w.st[1] = ChainTask(TaskHigh);
    w.st[2] = Schedule();
}

static void test_isr2_task_level_services_rejected(void)
{
    s_isr_body = body_task_level_services;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[1]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[2]);
    TEST_ASSERT_EQUAL_INT(3, rec.error_calls);
    TEST_ASSERT_EQUAL_INT(OSServiceId_Schedule, rec.last_service);
    TaskStateType s;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskState(TaskHigh, &s));
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, s);
    TEST_ASSERT_EQUAL_STRING("", s_trace);
}

static void body_activate_driver(void)
{
    w.st[0] = ActivateTask(TaskDriver); /* the interrupted, running task */
}

static void test_isr2_activate_running_task_is_limit(void)
{
    s_isr_body = body_activate_driver;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    TEST_ASSERT_EQUAL_UINT8(E_OS_LIMIT, w.st[0]);
    TEST_ASSERT_EQUAL_INT(1, rec.error_calls);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ActivateTask, rec.last_service);
}

static void body_leave_interrupts_suspended(void)
{
    SuspendAllInterrupts();
    SuspendOSInterrupts();
    w.st[0] = ActivateTask(TaskHigh); /* not allowed with interrupts suspended */
}

static void test_isr2_returning_with_interrupts_suspended(void)
{
    s_isr_body = body_leave_interrupts_suspended;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, w.st[0]);
    /* the wrapper unmasked them and reported it */
    assert_interrupts_unlocked();
    TEST_ASSERT_EQUAL_INT(2, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_ISR, rec.last_service);
    TEST_ASSERT_EQUAL_STRING("", s_trace);
    /* and interrupts still work */
    s_isr_body = body_activate_high;
    s_trace[0] = '\0';
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR2));
    TEST_ASSERT_EQUAL_STRING("I1 I2 H", s_trace);
}

/* ------------------------------------------------ category 1 ISRs */

static void body_isr1(void)
{
    w.in_isr = os_port_in_isr();
    w.st[0] = ActivateTask(TaskHigh);
    w.st[1] = GetTaskID(&w.id);
    w.st[2] = GetTaskState(TaskHigh, &w.state);
    /* the interrupt services are allowed */
    SuspendAllInterrupts();
    w.all_nesting = os_state.int_all_nesting;
    ResumeAllInterrupts();
    SuspendOSInterrupts();
    w.os_nesting = os_state.int_os_nesting;
    ResumeOSInterrupts();
}

static void test_isr1_os_services_rejected(void)
{
    s_isr_body = body_isr1;
    TEST_ASSERT_TRUE(isr_raise(KIND_ISR1));
    TEST_ASSERT_TRUE(w.in_isr);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[0]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[1]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_CALLEVEL, w.st[2]);
    TEST_ASSERT_EQUAL_INT(3, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT(1, w.all_nesting);
    TEST_ASSERT_EQUAL_UINT(1, w.os_nesting);
    assert_interrupts_unlocked();
    TEST_ASSERT_EQUAL_STRING("", s_trace); /* TaskHigh not activated */
}

/* ------------------------------------------- interrupt services */

static void test_interrupt_services_nesting(void)
{
    SuspendAllInterrupts();
    SuspendAllInterrupts();
    unsigned all2 = os_state.int_all_nesting;
    ResumeAllInterrupts();
    unsigned all1 = os_state.int_all_nesting;
    ResumeAllInterrupts();
    ResumeAllInterrupts(); /* unmatched: ignored */

    SuspendOSInterrupts();
    SuspendOSInterrupts();
    unsigned os2 = os_state.int_os_nesting;
    ResumeOSInterrupts();
    unsigned os1 = os_state.int_os_nesting;
    ResumeOSInterrupts();
    ResumeOSInterrupts();

    DisableAllInterrupts();
    DisableAllInterrupts(); /* doesn't nest */
    bool disabled = os_state.int_all_disabled;
    EnableAllInterrupts();
    bool enabled = !os_state.int_all_disabled;
    EnableAllInterrupts();

    /* mixed pairs */
    SuspendOSInterrupts();
    SuspendAllInterrupts();
    bool mixed_locked = os_int_locked();
    ResumeAllInterrupts();
    ResumeOSInterrupts();

    TEST_ASSERT_EQUAL_UINT(2, all2);
    TEST_ASSERT_EQUAL_UINT(1, all1);
    TEST_ASSERT_EQUAL_UINT(2, os2);
    TEST_ASSERT_EQUAL_UINT(1, os1);
    TEST_ASSERT_TRUE(disabled);
    TEST_ASSERT_TRUE(enabled);
    TEST_ASSERT_TRUE(mixed_locked);
    assert_interrupts_unlocked();
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

static void test_services_rejected_with_interrupts_masked(void)
{
    TaskType id = 0xEE;
    StatusType st[8];

    SuspendAllInterrupts();
    st[0] = ActivateTask(TaskHigh);
    st[1] = Schedule();
    st[2] = ChainTask(TaskHigh);
    st[3] = TerminateTask();
    st[4] = GetTaskID(&id); /* pure reads stay allowed */
    ResumeAllInterrupts();

    SuspendOSInterrupts();
    st[5] = ActivateTask(TaskHigh);
    ResumeOSInterrupts();

    DisableAllInterrupts();
    st[6] = ActivateTask(TaskHigh);
    EnableAllInterrupts();

    st[7] = ActivateTask(TaskHigh); /* allowed again */

    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, st[i]);
    }
    TEST_ASSERT_EQUAL_UINT8(E_OK, st[4]);
    TEST_ASSERT_EQUAL_UINT8(TaskDriver, id);
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, st[5]);
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, st[6]);
    TEST_ASSERT_EQUAL_UINT8(E_OK, st[7]);
    TEST_ASSERT_EQUAL_INT(6, rec.error_calls);
    TEST_ASSERT_EQUAL_STRING("H", s_trace); /* only the last activation */
}

static void test_task_ending_with_interrupts_suspended(void)
{
    s_mid_mask_and_return = true;
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskMid));
    /* TaskMid returned without TerminateTask, interrupts suspended: the
     * runner reported both and unmasked them. */
    assert_interrupts_unlocked();
    TEST_ASSERT_EQUAL_INT(2, rec.error_calls);
    TEST_ASSERT_EQUAL_UINT8(E_OS_SYS_DISABLEDINT, rec.last_error);
    TEST_ASSERT_EQUAL_INT(OSServiceId_TerminateTask, rec.last_service);
    TaskStateType s;
    TEST_ASSERT_EQUAL_UINT8(E_OK, GetTaskState(TaskMid, &s));
    TEST_ASSERT_EQUAL_UINT8(SUSPENDED, s);
    TEST_ASSERT_EQUAL_UINT8(E_OK, ActivateTask(TaskHigh));
    TEST_ASSERT_EQUAL_STRING("M H", s_trace);
}

/* ------------------------------ masking real interrupts (target only) */

#ifdef ESP_PLATFORM

static void suspend_all_twice(void)
{
    SuspendAllInterrupts();
    SuspendAllInterrupts();
}

/* Arms the interrupt, takes `lock` before it is due, holds it for 1 ms and
 * checks that the ISR ran only after `unlock` (and inner_unlock, if any:
 * after that one alone it must still be held off). */
static void check_held_off(void (*lock)(void), void (*inner_unlock)(void),
                           void (*unlock)(void), const char *what)
{
    setUp();
    s_isr_body = body_activate_high;
    unsigned before = s_isr_count;
    isr_arm(KIND_ISR2, 200);
    lock();
    busy_us(1000);
    unsigned during = s_isr_count;
    if (inner_unlock != NULL) {
        inner_unlock();
        busy_us(300);
        during += s_isr_count - before; /* must still be 0 extra */
    }
    unlock();
    bool ran = isr_wait(before);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before, during, what);
    TEST_ASSERT_TRUE_MESSAGE(ran, what);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("I1 I2 H", s_trace, what);
    assert_interrupts_unlocked();
}

static void test_masked_interrupt_runs_after_unmask(void)
{
    check_held_off(SuspendAllInterrupts, NULL, ResumeAllInterrupts, "SuspendAll");
    check_held_off(SuspendOSInterrupts, NULL, ResumeOSInterrupts, "SuspendOS");
    check_held_off(DisableAllInterrupts, NULL, EnableAllInterrupts, "DisableAll");
    check_held_off(suspend_all_twice, ResumeAllInterrupts, ResumeAllInterrupts,
                   "SuspendAll nested");
}

#else

static void test_masked_interrupt_runs_after_unmask(void)
{
    TEST_IGNORE_MESSAGE("needs real interrupts (target only)");
}

#endif

/* ------------------------------------------- GPIO ISR (C6 board only) */

#if TEST_HAVE_GPIO

static volatile unsigned s_gpio_count;

ISR(GpioIsr)
{
    s_gpio_count++;
    tr("G");
    (void)ActivateTask(TaskHigh);
}

static void test_gpio_isr_activates_task(void)
{
    const gpio_num_t pin = (gpio_num_t)TEST_GPIO_NUM;
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << TEST_GPIO_NUM,
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    TEST_ASSERT_EQUAL(ESP_OK, gpio_config(&io));
    TEST_ASSERT_EQUAL(ESP_OK, gpio_set_level(pin, 0));
    esp_err_t err = gpio_install_isr_service(0);
    TEST_ASSERT_TRUE(err == ESP_OK || err == ESP_ERR_INVALID_STATE);
    TEST_ASSERT_EQUAL(ESP_OK, gpio_isr_handler_add(pin, OS_ISR_GpioIsr, NULL));

    unsigned before = s_gpio_count;
    gpio_set_level(pin, 1); /* rising edge on our own pin */
    int64_t t0 = esp_timer_get_time();
    while (s_gpio_count == before && esp_timer_get_time() - t0 < 100000) {
    }
    tr("D");

    gpio_isr_handler_remove(pin);
    gpio_reset_pin(pin);
    TEST_ASSERT_EQUAL_UINT(before + 1, s_gpio_count);
    TEST_ASSERT_EQUAL_STRING("G H D", s_trace);
    TEST_ASSERT_EQUAL_INT(0, rec.error_calls);
}

#else

static void test_gpio_isr_activates_task(void)
{
    TEST_IGNORE_MESSAGE("needs a GPIO interrupt (ESP32-C6 board only)");
}

#endif

/* ------------------------------------------------------------ driver */

TASK(TaskDriver)
{
    RUN_TEST(test_isr2_activates_task_after_isr_returns);
    RUN_TEST(test_isr2_highest_woken_task_runs_first);
    RUN_TEST(test_isr2_context);
    RUN_TEST(test_isr2_task_level_services_rejected);
    RUN_TEST(test_isr2_activate_running_task_is_limit);
    RUN_TEST(test_isr2_returning_with_interrupts_suspended);
    RUN_TEST(test_isr1_os_services_rejected);
    RUN_TEST(test_interrupt_services_nesting);
    RUN_TEST(test_services_rejected_with_interrupts_masked);
    RUN_TEST(test_task_ending_with_interrupts_suspended);
    RUN_TEST(test_masked_interrupt_runs_after_unmask);
    RUN_TEST(test_gpio_isr_activates_task);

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
#ifdef ESP_PLATFORM
    timer_init();
#endif
    UNITY_BEGIN();
    StartOS(OSDEFAULTAPPMODE);

    printf("StartOS returned\nOSEK_TEST_RESULT: FAIL\n");
    for (;;) {
        vTaskDelay(1000);
    }
}
