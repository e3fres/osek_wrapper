/*
 * Weak default hook routines. Define a hook in the application to use it.
 * Kept in their own file so the defaults are only linked when needed.
 */
#include "os.h"

__attribute__((weak)) void ErrorHook(StatusType Error)
{
    (void)Error;
}

__attribute__((weak)) void PreTaskHook(void)
{
}

__attribute__((weak)) void PostTaskHook(void)
{
}

__attribute__((weak)) void StartupHook(void)
{
}

__attribute__((weak)) void ShutdownHook(StatusType Error)
{
    (void)Error;
}
