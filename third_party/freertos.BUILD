# FreeRTOS-Kernel with the POSIX (Linux) port, for host tests.
load("@rules_cc//cc:defs.bzl", "cc_library")

POSIX = "portable/ThirdParty/GCC/Posix"

cc_library(
    name = "kernel",
    srcs = [
        "event_groups.c",
        "list.c",
        "queue.c",
        "stream_buffer.c",
        "tasks.c",
        "timers.c",
        "portable/MemMang/heap_3.c",
        POSIX + "/port.c",
        POSIX + "/utils/wait_for_event.c",
    ],
    hdrs = glob(["include/*.h"]) + [
        POSIX + "/portmacro.h",
        POSIX + "/utils/wait_for_event.h",
    ],
    copts = ["-Wno-unused-parameter"],
    local_defines = ["_DEFAULT_SOURCE"],
    includes = [
        "include",
        POSIX,
        POSIX + "/utils",
    ],
    linkopts = ["-pthread"],
    deps = ["@@//tests:freertos_config"],
)

# Same headers under the "freertos/" prefix used by ESP-IDF
# (#include "freertos/FreeRTOS.h"), so portable code builds on both.
cc_library(
    name = "freertos",
    hdrs = glob(["include/*.h"]),
    include_prefix = "freertos",
    strip_include_prefix = "include",
    visibility = ["//visibility:public"],
    deps = [":kernel"],
)
