# OSEK/VDX OS on FreeRTOS - ESP-IDF component.
#
# The application provides osek_cfg.h. By default it is looked up in the
# project's main/ directory; override with
#   idf_build_set_property(OSEK_CONFIG_DIR <dir>)
# in the project CMakeLists.txt (after include(project.cmake), before project()).

idf_build_get_property(osek_cfg_dir OSEK_CONFIG_DIR)
if(NOT osek_cfg_dir)
    idf_build_get_property(project_dir PROJECT_DIR)
    set(osek_cfg_dir "${project_dir}/main")
endif()

idf_component_register(
    SRCS "src/startup.c" "src/task.c" "src/interrupt.c" "src/alarm.c" "src/os_config.c" "src/error.c" "src/hooks.c"
         "port/os_port_freertos.c"
    INCLUDE_DIRS "include" "${osek_cfg_dir}"
    PRIV_INCLUDE_DIRS "src" "port"
    REQUIRES freertos
    PRIV_REQUIRES esp_system log)

if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT EXISTS "${osek_cfg_dir}/osek_cfg.h")
    message(FATAL_ERROR "osek: ${osek_cfg_dir}/osek_cfg.h not found "
                        "(set the OSEK_CONFIG_DIR build property)")
endif()
