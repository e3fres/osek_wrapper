/*
 * Port interface: the only place the OSEK core touches FreeRTOS.
 * Implemented by os_port_freertos.c for ESP-IDF and for the upstream
 * FreeRTOS POSIX port used in host tests.
 */
#pragma once

#include <stdbool.h>

/* Called once by StartOS before anything else. */
void os_port_init(void);

/* Ends StartOS: deletes the calling thread (app_main on ESP-IDF). */
__attribute__((noreturn)) void os_port_start_finish(void);

/* Ends ShutdownOS: stops the OSEK layer for good. ESP-IDF either parks
 * (other ESP-IDF tasks keep running) or restarts, see CONFIG_OSEK_SHUTDOWN_*.
 * On the host port the scheduler is ended so the test process can exit. */
__attribute__((noreturn)) void os_port_shutdown(void);

/* True when called from interrupt context. */
bool os_port_in_isr(void);
