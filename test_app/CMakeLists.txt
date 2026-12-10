# Target test app: runs one of the shared scenarios (tests/scenarios) on the
# ESP32-C6 board or on the ESP32-C3 in QEMU. Each scenario has its own OSEK
# configuration, so each is a separate build (tools/idf.sh puts it in
# build_<chip>_<scenario>):
#
#   idf.py -D OSEK_SCENARIO=<name> ...
#
#   startup   test_startup.c  cfg_tasks   phase 1: StartOS, hooks, app modes
#   tasks     test_tasks.c    cfg_bcc1    phase 2: BCC1 task management
#   isr       test_isr.c      cfg_isr     phase 5: interrupts
#   alarms    test_alarms.c   cfg_alarms  phase 6: counters and alarms
cmake_minimum_required(VERSION 3.22)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

set(OSEK_SCENARIO "tasks" CACHE STRING "Scenario to run: startup | tasks | isr | alarms")
set(osek_scenario_startup_cfg cfg_tasks)
set(osek_scenario_tasks_cfg cfg_bcc1)
set(osek_scenario_isr_cfg cfg_isr)
set(osek_scenario_alarms_cfg cfg_alarms)
if(NOT DEFINED osek_scenario_${OSEK_SCENARIO}_cfg)
    message(FATAL_ERROR "unknown OSEK_SCENARIO '${OSEK_SCENARIO}'")
endif()
idf_build_set_property(OSEK_SCENARIO "${OSEK_SCENARIO}")
idf_build_set_property(OSEK_CONFIG_DIR
    "${CMAKE_CURRENT_LIST_DIR}/../tests/scenarios/${osek_scenario_${OSEK_SCENARIO}_cfg}")

project(osek_test_app)
