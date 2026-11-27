load("@rules_cc//cc:defs.bzl", "cc_library")

cc_library(
    name = "unity",
    srcs = ["src/unity.c"],
    hdrs = [
        "src/unity.h",
        "src/unity_internals.h",
    ],
    defines = ["UNITY_INCLUDE_DOUBLE"],
    includes = ["src"],
    visibility = ["//visibility:public"],
)
