"""Build the OSEK OS for one application configuration (host builds)."""

load("@rules_cc//cc:defs.bzl", "cc_library")

def osek_os(name, config, freertos = "@freertos_kernel//:freertos", **kwargs):
    """OSEK OS library.

    Args:
      name: target name.
      config: cc_library providing osek_cfg.h (on its include path).
      freertos: FreeRTOS library with "freertos/..." headers.
      **kwargs: passed to cc_library.
    """
    cc_library(
        name = name,
        srcs = ["//components/osek:srcs"],
        copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter"],
        deps = [
            config,
            freertos,
            "//components/osek:headers",
            "//components/osek:internal_headers",
        ],
        **kwargs
    )
