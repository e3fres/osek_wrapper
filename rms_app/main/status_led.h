/* On-board status LED: toggled at the start of every job of the slowest RMS
 * task (Task80ms), so it blinks at 6.25 Hz (80 ms on, 80 ms off). */
#pragma once

#include <stdbool.h>

void status_led_init(void); /* LED off */
void status_led_set(bool on);
void status_led_toggle(void);
