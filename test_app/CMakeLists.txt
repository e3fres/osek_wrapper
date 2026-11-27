# Target test app: runs the shared scenarios (tests/scenarios) on the
# ESP32-C6 board and on the ESP32-C3 in QEMU.
cmake_minimum_required(VERSION 3.22)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# OSEK configuration used by the scenario
idf_build_set_property(OSEK_CONFIG_DIR "${CMAKE_CURRENT_LIST_DIR}/../tests/scenarios/cfg_tasks")

project(osek_test_app)
