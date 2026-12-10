set(scenarios "${CMAKE_CURRENT_LIST_DIR}/../../tests/scenarios")
set(osek "${CMAKE_CURRENT_LIST_DIR}/../../components/osek")

# Scenario sources, see ../CMakeLists.txt
idf_build_get_property(scenario OSEK_SCENARIO)
if(scenario STREQUAL "startup")
    set(srcs "${scenarios}/test_startup.c" "${scenarios}/cfg_tasks/tasks.c")
elseif(scenario STREQUAL "isr")
    set(srcs "${scenarios}/test_isr.c")
elseif(scenario STREQUAL "alarms")
    set(srcs "${scenarios}/test_alarms.c")
else()
    set(srcs "${scenarios}/test_tasks.c")
endif()

idf_component_register(
    SRCS "app_main.c" ${srcs}
    INCLUDE_DIRS "${scenarios}"
    # white-box access to OS internals, as in the host tests
    PRIV_INCLUDE_DIRS "${osek}/src" "${osek}/port"
    PRIV_REQUIRES osek unity freertos esp_driver_gptimer esp_driver_gpio esp_timer)
