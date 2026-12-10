/*
 * Interrupt handling (OSEK 2.2.3, 12.4 and 13.3): the interrupt services,
 * the category 2 ISR wrapper and the call level of ISRs. See plan §3.6.
 *
 * The counters live in os_state. They change only while interrupts are
 * masked (after masking on Suspend/Disable, before unmasking on
 * Resume/Enable), so no interrupt sees them half updated.
 */
#include "os_internal.h"
#include "os_port.h"

/* Mask state to restore; separate, as the two pairs may be mixed. */
static unsigned s_disable_saved; /* before DisableAllInterrupts */
static unsigned s_suspend_saved; /* before the outermost SuspendAllInterrupts */

/* Order in which the three locks were taken, for os_int_force_unlock(). */
enum { LOCK_DISABLE_ALL, LOCK_SUSPEND_ALL, LOCK_SUSPEND_OS, LOCK_KINDS };
static unsigned s_lock_seq[LOCK_KINDS];
static unsigned s_seq;

void DisableAllInterrupts(void)
{
    if (os_state.int_all_disabled) {
        return; /* doesn't nest */
    }
    unsigned prev = os_port_int_disable_all();
    s_disable_saved = prev;
    s_lock_seq[LOCK_DISABLE_ALL] = ++s_seq;
    os_state.int_all_disabled = true;
}

void EnableAllInterrupts(void)
{
    if (!os_state.int_all_disabled) {
        return;
    }
    os_state.int_all_disabled = false;
    os_port_int_restore_all(s_disable_saved);
}

void SuspendAllInterrupts(void)
{
    if (os_state.int_all_nesting == 0) {
        unsigned prev = os_port_int_disable_all();
        s_suspend_saved = prev;
        s_lock_seq[LOCK_SUSPEND_ALL] = ++s_seq;
    }
    os_state.int_all_nesting++;
}

void ResumeAllInterrupts(void)
{
    if (os_state.int_all_nesting == 0) {
        return;
    }
    if (--os_state.int_all_nesting == 0) {
        os_port_int_restore_all(s_suspend_saved);
    }
}

void SuspendOSInterrupts(void)
{
    if (os_state.int_os_nesting == 0) {
        os_port_int_suspend_os();
        s_lock_seq[LOCK_SUSPEND_OS] = ++s_seq;
    }
    os_state.int_os_nesting++;
}

void ResumeOSInterrupts(void)
{
    if (os_state.int_os_nesting == 0) {
        return;
    }
    if (--os_state.int_os_nesting == 0) {
        os_port_int_resume_os();
    }
}

void os_int_force_unlock(void)
{
    /* Undo the locks still held, the last one taken first, so each
     * restores the mask state from before it. */
    for (;;) {
        bool held[LOCK_KINDS] = {
            [LOCK_DISABLE_ALL] = os_state.int_all_disabled,
            [LOCK_SUSPEND_ALL] = os_state.int_all_nesting != 0,
            [LOCK_SUSPEND_OS] = os_state.int_os_nesting != 0,
        };
        int last = -1;
        for (int k = 0; k < LOCK_KINDS; k++) {
            if (held[k] && (last < 0 || s_lock_seq[k] > s_lock_seq[last])) {
                last = k;
            }
        }
        switch (last) {
        case LOCK_DISABLE_ALL:
            EnableAllInterrupts();
            break;
        case LOCK_SUSPEND_ALL:
            os_state.int_all_nesting = 1;
            ResumeAllInterrupts();
            break;
        case LOCK_SUSPEND_OS:
            os_state.int_os_nesting = 1;
            ResumeOSInterrupts();
            break;
        default:
            return; /* nothing held */
        }
    }
}

bool os_in_isr1(void)
{
    return os_port_in_isr() && os_state.isr2_nesting == 0;
}

/* ------------------------------------------------- category 2 wrapper */

void os_isr2_enter(os_isr_frame_t *frame)
{
    os_port_isr_enter();
    frame->level = (uint8_t)os_state.level;
    os_state.isr2_nesting++;
    os_state.level = OS_LEVEL_ISR2;
}

void os_isr2_exit(const os_isr_frame_t *frame)
{
    /* A category 2 ISR only runs with interrupts unmasked, so anything
     * still masked now was left by the ISR. */
    if (os_int_locked()) {
        os_int_force_unlock();
#if OS_STATUS_EXTENDED
        os_report_error(OSServiceId_ISR, E_OS_SYS_DISABLEDINT);
#endif
    }
    os_state.level = (os_level_t)frame->level;
    os_state.isr2_nesting--;
    os_port_isr_exit();
}
