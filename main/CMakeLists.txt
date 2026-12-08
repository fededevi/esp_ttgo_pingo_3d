idf_component_register(
    SRCS "esp3d.c" "display.c" "ttgobackend.c"
    INCLUDE_DIRS "."
    REQUIRES pingo esp_lcd esp_driver_gpio esp_driver_spi esp_timer)
