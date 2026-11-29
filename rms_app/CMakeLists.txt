# Rate monotonic scheduling demo/test: 7 periodic OSEK tasks (1.25 ms .. 80 ms)
# released by a 1.25 ms gptimer tick interrupt. See main/rms_main.c.
cmake_minimum_required(VERSION 3.22)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# osek_cfg.h is in main/ (the default OSEK_CONFIG_DIR)
project(osek_rms_app)
