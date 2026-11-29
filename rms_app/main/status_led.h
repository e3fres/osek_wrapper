/* On-board status LED: on while the slowest RMS task (Task80ms) runs a job. */
#pragma once

#include <stdbool.h>

void status_led_init(void);
void status_led_set(bool on);
