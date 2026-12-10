/*
 * Rate monotonic scheduling test on OSEK/FreeRTOS.
 *
 * Seven basic, preemptive tasks with periods 1.25, 2.5, 5, 10, 20, 40 and
 * 80 ms, rate monotonic priorities (shortest period highest, osek_cfg.h),
 * all autostarted (released together at t = 0). A gptimer interrupt every
 * 1.25 ms releases them: on tick n every task whose period (in ticks)
 * divides n is activated with ActivateTask from the ISR.
 *
 * Each activation busy-loops for a calibrated amount of CPU time, so the
 * tasks together use CONFIG_RMS_LOAD_PERCENT of the CPU. The deadline of a
 * job is its period (the next release). With BCC1 a job that is still
 * running at its next release can't be activated again: ActivateTask
 * returns E_OS_LIMIT, which is counted as an overrun (deadline miss).
 *
 * A plain FreeRTOS task below the OSEK band prints the statistics every
 * second. After CONFIG_RMS_DURATION_MS the tick stops releasing tasks and the
 * run is checked:
 *   - every task was activated 1 + ticks / period times, and completed each
 *   - no overruns
 *   - worst-case response time (release to TerminateTask) < period
 * Without CONFIG_RMS_STRICT_TIMING (QEMU) the last two only warn, and the
 * first allows for the overruns: activations + overruns = 1 + ticks / period.
 * and "OSEK_TEST_RESULT: PASS | FAIL" is printed (for tools/board.sh and
 * tools/qemu.sh).
 *
 * The tick is a category 2 ISR, ISR(RmsTick), called from the gptimer
 * alarm callback. A plain callback is category 1 and may not call
 * ActivateTask (E_OS_CALLEVEL).
 */
#include <inttypes.h>
#include <stdio.h>

#include "driver/gptimer.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "os.h"
#include "sdkconfig.h"
#include "status_led.h"

#define RMS_TICK_US   1250u
#define RMS_NUM_TASKS 7
#define RMS_TICKS     ((uint32_t)((uint64_t)CONFIG_RMS_DURATION_MS * 1000u / RMS_TICK_US))

_Static_assert(OS_NUM_TASKS == RMS_NUM_TASKS, "osek_cfg.h must define the 7 RMS tasks");

/* Period in ticks, indexed by TaskType (configuration order). */
static const uint32_t period_ticks[RMS_NUM_TASKS] = {
    [Task1250us] = 1, [Task2500us] = 2, [Task5ms] = 4,   [Task10ms] = 8,
    [Task20ms] = 16,  [Task40ms] = 32,  [Task80ms] = 64,
};

#define RMS_X_NAME(name, prio, type, sched, stack, autostart) [name] = #name,
static const char *const task_name[RMS_NUM_TASKS] = {OS_TASKS(RMS_X_NAME)};
#undef RMS_X_NAME

typedef struct {
    volatile int64_t release_us;    /* release time of the current job (ISR) */
    volatile uint32_t activations;  /* successful activations, autostart included */
    volatile uint32_t overruns;     /* releases refused with E_OS_LIMIT */
    volatile uint32_t completions;  /* jobs that reached TerminateTask */
    volatile uint32_t max_start_us; /* worst release -> start of the body */
    volatile uint32_t max_resp_us;  /* worst release -> end of the job */
} rms_stats_t;

static rms_stats_t s_stats[RMS_NUM_TASKS];
static uint32_t s_work_iters[RMS_NUM_TASKS]; /* busy-loop length per job */
static uint32_t s_work_us[RMS_NUM_TASKS];    /* the CPU time it stands for */

static gptimer_handle_t s_timer;
static volatile uint32_t s_tick;
static volatile bool s_done;
static volatile int64_t s_last_tick_us;
static volatile uint32_t s_max_tick_jitter_us; /* |tick interval - 1250 us| */
static volatile uint32_t s_max_jitter_tick;    /* tick where it happened */
static volatile uint32_t s_error_hook_calls;
static volatile StatusType s_last_error;
static int64_t s_t0_us;                     /* StartupHook: release of the autostart jobs */
static volatile int64_t s_first_tick_us[4]; /* diagnostics: first tick ISR entries */

/* ------------------------------------------------------------- work */

static void __attribute__((noinline)) busy(uint32_t iters)
{
    for (volatile uint32_t i = 0; i < iters; i++) {
    }
}

/* Iterations of busy() per microsecond of CPU time, measured before StartOS
 * (no OSEK task runs yet; the FreeRTOS tick adds a little). */
static float calibrate(void)
{
    const uint32_t iters = 200000;
    busy(iters / 10); /* warm up the cache */
    int64_t t0 = esp_timer_get_time();
    busy(iters);
    int64_t dt = esp_timer_get_time() - t0;
    return (float)iters / (float)(dt > 0 ? dt : 1);
}

static void update_max(volatile uint32_t *max, int64_t value)
{
    if (value > (int64_t)*max) {
        *max = (uint32_t)value;
    }
}

/* Measurement around the work of one job: job_begin() at the start of a
 * task body, job_end() just before TerminateTask(). */
typedef struct {
    TaskType id;
    int64_t release_us;
    int64_t start_us;
} rms_job_t;

static rms_job_t job_begin(TaskType id)
{
    return (rms_job_t){
        .id = id,
        .release_us = s_stats[id].release_us,
        .start_us = esp_timer_get_time(),
    };
}

static void job_end(const rms_job_t *job)
{
    rms_stats_t *s = &s_stats[job->id];
    int64_t end = esp_timer_get_time();
    update_max(&s->max_start_us, job->start_us - job->release_us);
    update_max(&s->max_resp_us, end - job->release_us);
    s->completions++;
}

/* ------------------------------------------------------- task bodies */

TASK(Task1250us)
{
    rms_job_t job = job_begin(Task1250us);
    busy(s_work_iters[Task1250us]);
    job_end(&job);
    TerminateTask();
}

TASK(Task2500us)
{
    rms_job_t job = job_begin(Task2500us);
    busy(s_work_iters[Task2500us]);
    job_end(&job);
    TerminateTask();
}

TASK(Task5ms)
{
    rms_job_t job = job_begin(Task5ms);
    busy(s_work_iters[Task5ms]);
    job_end(&job);
    TerminateTask();
}

TASK(Task10ms)
{
    rms_job_t job = job_begin(Task10ms);
    busy(s_work_iters[Task10ms]);
    job_end(&job);
    TerminateTask();
}

TASK(Task20ms)
{
    rms_job_t job = job_begin(Task20ms);
    busy(s_work_iters[Task20ms]);
    job_end(&job);
    TerminateTask();
}

TASK(Task40ms)
{
    rms_job_t job = job_begin(Task40ms);
    busy(s_work_iters[Task40ms]);
    job_end(&job);
    TerminateTask();
}

TASK(Task80ms)
{
    rms_job_t job = job_begin(Task80ms);
    status_led_toggle(); /* one blink edge per job of the slowest task */
    busy(s_work_iters[Task80ms]);
    job_end(&job);
    TerminateTask();
}

/* ------------------------------------------------------- tick ISR */

ISR(RmsTick)
{
    int64_t now = esp_timer_get_time();
    if (s_tick < 4) {
        s_first_tick_us[s_tick] = now;
    }
    int64_t interval = now - s_last_tick_us;
    s_last_tick_us = now;

    uint32_t n = s_tick + 1;
    if (n > RMS_TICKS) {
        return; /* finished: no more releases */
    }
    s_tick = n;
    int64_t jitter = interval > RMS_TICK_US ? interval - RMS_TICK_US : RMS_TICK_US - interval;
    if (jitter > (int64_t)s_max_tick_jitter_us) {
        s_max_tick_jitter_us = (uint32_t)jitter;
        s_max_jitter_tick = n;
    }

    for (TaskType i = 0; i < RMS_NUM_TASKS; i++) {
        if (n % period_ticks[i] != 0) {
            continue;
        }
        if (ActivateTask(i) == E_OK) {
            /* The task can only start after this ISR returns. */
            s_stats[i].release_us = now;
            s_stats[i].activations++;
        } else {
            s_stats[i].overruns++; /* still running: deadline missed */
        }
    }
    if (n == RMS_TICKS) {
        s_done = true;
    }
}

static bool on_tick(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *ctx)
{
    (void)timer;
    (void)edata;
    (void)ctx;
    OS_ISR_RmsTick(NULL);
    return false; /* ActivateTask already requested the context switch */
}

/* ------------------------------------------------------------- hooks */

void StartupHook(void)
{
    /* Autostart releases every task at t = 0, right after this hook. */
    int64_t t0 = esp_timer_get_time();
    for (TaskType i = 0; i < RMS_NUM_TASKS; i++) {
        s_stats[i].release_us = t0;
        s_stats[i].activations = 1;
    }
    s_last_tick_us = t0;
    s_t0_us = t0;
    ESP_ERROR_CHECK(gptimer_start(s_timer));
}

void ErrorHook(StatusType Error)
{
    /* Also called from the tick ISR (E_OS_LIMIT): count only. */
    s_error_hook_calls++;
    s_last_error = Error;
}

/* --------------------------------------------------------- monitor */

static void print_stats(void)
{
    uint32_t tick = s_tick;
    printf("t=%" PRIu32 ".%03" PRIu32 " s  tick=%" PRIu32 "  tick jitter max %" PRIu32
           " us (tick %" PRIu32 ")  ErrorHook %" PRIu32 "\n",
           tick * RMS_TICK_US / 1000000u, tick * RMS_TICK_US / 1000u % 1000u, tick,
           s_max_tick_jitter_us, s_max_jitter_tick, s_error_hook_calls);
    printf("  %-11s %7s %6s %8s %8s %4s %10s %9s\n", "task", "period", "work", "act", "done",
           "ovr", "max start", "max resp");
    for (TaskType i = 0; i < RMS_NUM_TASKS; i++) {
        const rms_stats_t *s = &s_stats[i];
        printf("  %-11s %5" PRIu32 "us %4" PRIu32 "us %8" PRIu32 " %8" PRIu32 " %4" PRIu32
               " %8" PRIu32 "us %7" PRIu32 "us\n",
               task_name[i], period_ticks[i] * RMS_TICK_US, s_work_us[i], s->activations,
               s->completions, s->overruns, s->max_start_us, s->max_resp_us);
    }
}

#if CONFIG_RMS_STRICT_TIMING
#define RMS_TIMING_STRICT 1
#else
#define RMS_TIMING_STRICT 0
#endif

static bool check_results(void)
{
    bool ok = true;
    uint32_t warnings = 0;
    /* Deadline misses: failures, or warnings without strict timing. */
    const char *const miss = RMS_TIMING_STRICT ? "FAIL" : "WARNING";

    for (TaskType i = 0; i < RMS_NUM_TASKS; i++) {
        const rms_stats_t *s = &s_stats[i];
        uint32_t expected = 1 + RMS_TICKS / period_ticks[i];
        uint32_t period_us = period_ticks[i] * RMS_TICK_US;
        /* Every release is either an activation or an overrun. */
        uint32_t released = RMS_TIMING_STRICT ? s->activations : s->activations + s->overruns;
        if (released != expected) {
            printf("FAIL %s: %" PRIu32 " activations + %" PRIu32 " overruns, expected %" PRIu32
                   " releases\n",
                   task_name[i], s->activations, RMS_TIMING_STRICT ? 0 : s->overruns, expected);
            ok = false;
        }
        if (s->completions != s->activations) {
            printf("FAIL %s: %" PRIu32 " of %" PRIu32 " jobs completed\n", task_name[i],
                   s->completions, s->activations);
            ok = false;
        }
        if (s->overruns != 0) {
            printf("%s %s: %" PRIu32 " overruns\n", miss, task_name[i], s->overruns);
            warnings++;
        }
        if (s->max_resp_us >= period_us) {
            printf("%s %s: worst response %" PRIu32 " us >= deadline %" PRIu32 " us\n", miss,
                   task_name[i], s->max_resp_us, period_us);
            warnings++;
        }
    }
    if (RMS_TIMING_STRICT) {
        ok = ok && warnings == 0;
    } else if (warnings != 0) {
        printf("%" PRIu32 " deadline warning(s): timing isn't checked here "
               "(CONFIG_RMS_STRICT_TIMING off, e.g. QEMU)\n",
               warnings);
    }
    return ok;
}

/* Plain FreeRTOS task at priority 1, below the OSEK band: it only gets the
 * CPU the OSEK tasks leave over. */
static void monitor_task(void *arg)
{
    (void)arg;
    while (!s_done) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        print_stats();
    }
    vTaskDelay(pdMS_TO_TICKS(200)); /* let the last jobs (<= 80 ms) finish */
    ESP_ERROR_CHECK(gptimer_stop(s_timer));

    printf("=== final\n");
    print_stats();
    printf("first ticks after start (us):");
    for (int i = 0; i < 4; i++) {
        printf(" %" PRId64, s_first_tick_us[i] - s_t0_us);
    }
    printf("\n");
    bool ok = check_results();
    printf("OSEK_TEST_RESULT: %s\n", ok ? "PASS" : "FAIL");
    fflush(stdout);
    ShutdownOS(E_OK);
}

/* ------------------------------------------------------------ main */

void app_main(void)
{
    status_led_init();
    float iters_per_us = calibrate();
    uint32_t total_ppm = 0;
    for (TaskType i = 0; i < RMS_NUM_TASKS; i++) {
        uint32_t period_us = period_ticks[i] * RMS_TICK_US;
        s_work_us[i] = period_us * CONFIG_RMS_LOAD_PERCENT / 100u / RMS_NUM_TASKS;
        s_work_iters[i] = (uint32_t)(s_work_us[i] * iters_per_us);
        total_ppm += s_work_us[i] * 1000000u / period_us;
    }
    printf("RMS: 7 tasks, tick %u us, load %d%% (%" PRIu32 ".%" PRIu32 "%% configured), "
           "%" PRIu32 " ticks (%d ms), busy loop %.1f iter/us\n",
           RMS_TICK_US, CONFIG_RMS_LOAD_PERCENT, total_ppm / 10000u, total_ppm / 1000u % 10u,
           RMS_TICKS, CONFIG_RMS_DURATION_MS, (double)iters_per_us);

    const gptimer_config_t timer_cfg = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000, /* 1 us per count */
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&timer_cfg, &s_timer));
    const gptimer_event_callbacks_t cbs = {.on_alarm = on_tick};
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(s_timer, &cbs, NULL));
    ESP_ERROR_CHECK(gptimer_enable(s_timer));
    const gptimer_alarm_config_t alarm = {
        .alarm_count = RMS_TICK_US,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(s_timer, &alarm));

    xTaskCreate(monitor_task, "rms_monitor", 4096, NULL, 1, NULL);

    StartOS(OSDEFAULTAPPMODE); /* starts the tick in StartupHook; does not return */
}
