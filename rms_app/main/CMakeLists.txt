idf_component_register(
    SRCS "rms_main.c" "status_led.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES osek freertos esp_driver_gptimer esp_driver_gpio esp_timer)
