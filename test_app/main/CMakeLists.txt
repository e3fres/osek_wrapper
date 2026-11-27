set(scenarios "${CMAKE_CURRENT_LIST_DIR}/../../tests/scenarios")
set(osek "${CMAKE_CURRENT_LIST_DIR}/../../components/osek")

idf_component_register(
    SRCS "app_main.c"
         "${scenarios}/test_startup.c"
         "${scenarios}/cfg_tasks/tasks.c"
    INCLUDE_DIRS "${scenarios}"
    # white-box access to OS internals, as in the host tests
    PRIV_INCLUDE_DIRS "${osek}/src" "${osek}/port"
    PRIV_REQUIRES osek unity freertos)
