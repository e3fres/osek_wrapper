/*
 * Counters and alarms (OSEK 2.2.3, 9 and 13.6). See plan §3.5.
 *
 * Each counter keeps its armed alarms in a delta list sorted by expiry, so a
 * tick only looks at the head. A TICK counter is advanced at interrupt
 * level on every FreeRTOS tick (the port's tick source, run as a category
 * 2 ISR); a SOFT counter by IncrementCounter().
 *
 * Expired alarms are taken off the list inside the critical section; their
 * actions run after it, since ActivateTask may switch tasks.
 */
#include <stddef.h>

#include "os_internal.h"
#include "os_port.h"

os_ccb_t os_ccb[OS_NUM_COUNTERS + 1];
os_acb_t os_acb[OS_NUM_ALARMS + 1];

#define OS_X_IS_TICK(name, max, ticksperbase, mincycle, type) +(OS_COUNTER_##type == OS_COUNTER_TICK)
enum { OS_NUM_TICK_COUNTERS = 0 OS_COUNTERS(OS_X_IS_TICK) };
#undef OS_X_IS_TICK

static inline const AlarmBaseType *alarm_base(AlarmType id)
{
    return &os_counter_cfg[os_alarm_cfg[id].counter].base;
}

/* ------------------------------------- delta list (in critical section) */

/* Inserts `a` to expire `ticks` (>= 1) ticks from now, after the alarms
 * that expire at the same tick. */
static void list_insert(os_ccb_t *c, os_acb_t *a, uint64_t ticks)
{
    os_acb_t **link = &c->head;
    while (*link != NULL && (*link)->delta <= ticks) {
        ticks -= (*link)->delta;
        link = &(*link)->next;
    }
    a->delta = ticks;
    a->next = *link;
    if (a->next != NULL) {
        a->next->delta -= ticks;
    }
    *link = a;
}

static void list_remove(os_ccb_t *c, os_acb_t *a)
{
    os_acb_t **link = &c->head;
    while (*link != a) {
        link = &(*link)->next;
    }
    *link = a->next;
    if (a->next != NULL) {
        a->next->delta += a->delta;
    }
    a->next = NULL;
}

static uint64_t list_remaining(const os_ccb_t *c, const os_acb_t *a)
{
    uint64_t ticks = 0;
    for (const os_acb_t *p = c->head; p != NULL; p = p->next) {
        ticks += p->delta;
        if (p == a) {
            break;
        }
    }
    return ticks;
}

/* ------------------------------------------------------------ expiry */

static void alarm_action(AlarmType id)
{
    const os_alarm_cfg_t *a = &os_alarm_cfg[id];
    switch (a->action) {
    case OS_ALARM_ACTIVATETASK:
        /* A task that is still active gives E_OS_LIMIT, reported to
         * ErrorHook by ActivateTask: the normal BCC1 overrun. */
        (void)ActivateTask(a->task);
        break;
    case OS_ALARM_ALARMCALLBACK: {
        os_level_t saved = os_state.level;
        os_state.level = OS_LEVEL_ALARMCALLBACK;
        a->callback();
        os_state.level = saved;
        break;
    }
    default: /* SETEVENT: rejected by the configuration until phase 4 */
        break;
    }
}

/* Advances counter `id` by one tick and runs the actions of the alarms
 * that expire. */
static void counter_tick(CounterType id)
{
    os_ccb_t *c = &os_ccb[id];
    const TickType max = os_counter_cfg[id].base.maxallowedvalue;
    AlarmType expired[OS_NUM_ALARMS + 1];
    unsigned n = 0;

    os_port_enter_critical();
    c->value = c->value == max ? 0 : c->value + 1;
    if (c->head != NULL) {
        c->head->delta--;
        while (c->head != NULL && c->head->delta == 0) {
            os_acb_t *a = c->head;
            c->head = a->next; /* its delta was relative to `a`, i.e. to now */
            a->next = NULL;
            expired[n++] = (AlarmType)(a - os_acb);
            if (a->cycle != 0) {
                list_insert(c, a, a->cycle);
            } else {
                a->armed = false;
            }
        }
    }
    os_port_exit_critical();

    for (unsigned i = 0; i < n; i++) {
        alarm_action(expired[i]);
    }
}

/* Every FreeRTOS tick, at interrupt level (port tick source). */
static void system_tick(void)
{
    if (!os_state.running) {
        return; /* after ShutdownOS */
    }
    os_isr_frame_t frame;
    os_isr2_enter(&frame);
    for (CounterType i = 0; i != OS_NUM_COUNTERS; i++) {
        if (os_counter_cfg[i].type == OS_COUNTER_TICK) {
            counter_tick(i);
        }
    }
    os_isr2_exit(&frame);
}

void os_alarm_init(void)
{
    for (CounterType i = 0; i != OS_NUM_COUNTERS; i++) {
        os_ccb[i].value = 0;
        os_ccb[i].head = NULL;
    }
    for (AlarmType i = 0; i != OS_NUM_ALARMS; i++) {
        os_acb[i] = (os_acb_t){0};
    }
}

void os_alarm_autostart(AppModeType mode)
{
    for (AlarmType i = 0; i != OS_NUM_ALARMS; i++) {
        const os_alarm_cfg_t *a = &os_alarm_cfg[i];
        if (a->autostart & (1UL << mode)) {
            (void)SetRelAlarm(i, a->alarmtime, a->cycletime); /* reports errors */
        }
    }
    if (OS_NUM_TICK_COUNTERS != 0) {
        os_port_tick_start(system_tick);
    }
}

/* ------------------------------------------------------------ services */

#if OS_STATUS_EXTENDED
/* Call level and ID checks shared by the alarm services. */
static StatusType check_alarm(AlarmType id)
{
    if (!os_state.running || os_in_isr1() || os_state.level == OS_LEVEL_ALARMCALLBACK) {
        return E_OS_CALLEVEL;
    }
    if (!os_id_valid(id, OS_NUM_ALARMS)) {
        return E_OS_ID;
    }
    return E_OK;
}

static bool cycle_invalid(const AlarmBaseType *b, TickType cycle)
{
    return cycle != 0 && (cycle < b->mincycle || cycle > b->maxallowedvalue);
}
#endif

static StatusType report(OSServiceIdType service, StatusType st)
{
    if (st != E_OK) {
        os_report_error(service, st);
    }
    return st;
}

StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info)
{
#if OS_STATUS_EXTENDED
    StatusType st = check_alarm(AlarmID);
    if (st != E_OK) {
        return report(OSServiceId_GetAlarmBase, st);
    }
#endif
    *Info = *alarm_base(AlarmID);
    return E_OK;
}

StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick)
{
#if OS_STATUS_EXTENDED
    StatusType st = check_alarm(AlarmID);
    if (st != E_OK) {
        return report(OSServiceId_GetAlarm, st);
    }
#endif
    const os_acb_t *a = &os_acb[AlarmID];
    bool armed;
    uint64_t ticks = 0;

    os_port_enter_critical();
    armed = a->armed;
    if (armed) {
        ticks = list_remaining(&os_ccb[os_alarm_cfg[AlarmID].counter], a);
    }
    os_port_exit_critical();

    if (!armed) {
        return report(OSServiceId_GetAlarm, E_OS_NOFUNC);
    }
    /* Up to maxallowedvalue + 1 (SetAbsAlarm to the current value); that
     * only overflows TickType for a 32-bit counter. */
    *Tick = ticks > UINT32_MAX ? UINT32_MAX : (TickType)ticks;
    return E_OK;
}

StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle)
{
#if OS_STATUS_EXTENDED
    StatusType st = check_alarm(AlarmID);
    if (st == E_OK) {
        const AlarmBaseType *b = alarm_base(AlarmID);
        /* increment 0 is rejected as in AUTOSAR (OSEK leaves it open) */
        if (increment == 0 || increment > b->maxallowedvalue || cycle_invalid(b, cycle)) {
            st = E_OS_VALUE;
        }
    }
    if (st != E_OK) {
        return report(OSServiceId_SetRelAlarm, st);
    }
#endif
    os_acb_t *a = &os_acb[AlarmID];
    bool busy;

    os_port_enter_critical();
    busy = a->armed;
    if (!busy) {
        a->armed = true;
        a->cycle = cycle;
        list_insert(&os_ccb[os_alarm_cfg[AlarmID].counter], a, increment);
    }
    os_port_exit_critical();

    return report(OSServiceId_SetRelAlarm, busy ? E_OS_STATE : E_OK);
}

StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle)
{
#if OS_STATUS_EXTENDED
    StatusType st = check_alarm(AlarmID);
    if (st == E_OK) {
        const AlarmBaseType *b = alarm_base(AlarmID);
        if (start > b->maxallowedvalue || cycle_invalid(b, cycle)) {
            st = E_OS_VALUE;
        }
    }
    if (st != E_OK) {
        return report(OSServiceId_SetAbsAlarm, st);
    }
#endif
    const TickType max = alarm_base(AlarmID)->maxallowedvalue;
    os_acb_t *a = &os_acb[AlarmID];
    os_ccb_t *c = &os_ccb[os_alarm_cfg[AlarmID].counter];
    bool busy;

    os_port_enter_critical();
    busy = a->armed;
    if (!busy) {
        /* Ticks until the counter next reaches `start`; a full wrap if it
         * is there now. */
        TickType now = c->value;
        uint64_t ticks = start > now ? (uint64_t)(start - now)
                                     : (uint64_t)max + 1 - (now - start);
        a->armed = true;
        a->cycle = cycle;
        list_insert(c, a, ticks);
    }
    os_port_exit_critical();

    return report(OSServiceId_SetAbsAlarm, busy ? E_OS_STATE : E_OK);
}

StatusType CancelAlarm(AlarmType AlarmID)
{
#if OS_STATUS_EXTENDED
    StatusType st = check_alarm(AlarmID);
    if (st != E_OK) {
        return report(OSServiceId_CancelAlarm, st);
    }
#endif
    os_acb_t *a = &os_acb[AlarmID];
    bool armed;

    os_port_enter_critical();
    armed = a->armed;
    if (armed) {
        list_remove(&os_ccb[os_alarm_cfg[AlarmID].counter], a);
        a->armed = false;
    }
    os_port_exit_critical();

    return report(OSServiceId_CancelAlarm, armed ? E_OK : E_OS_NOFUNC);
}

StatusType IncrementCounter(CounterType CounterID)
{
#if OS_STATUS_EXTENDED
    StatusType st = E_OK;
    if (!os_state.running || os_in_isr1() || os_state.level == OS_LEVEL_ALARMCALLBACK) {
        st = E_OS_CALLEVEL;
    } else if (os_int_locked()) {
        st = E_OS_SYS_DISABLEDINT; /* expired alarms may activate tasks */
    } else if (!os_id_valid(CounterID, OS_NUM_COUNTERS) ||
               os_counter_cfg[CounterID].type != OS_COUNTER_SOFT) {
        st = E_OS_ID;
    }
    if (st != E_OK) {
        return report(OSServiceId_IncrementCounter, st);
    }
#endif
    /* At task level, run every expired alarm's action before any task it
     * activates (as from an ISR). */
    bool task_level = !os_port_in_isr();
    if (task_level) {
        os_port_sched_lock();
    }
    counter_tick(CounterID);
    if (task_level) {
        os_port_sched_unlock();
    }
    return E_OK;
}
