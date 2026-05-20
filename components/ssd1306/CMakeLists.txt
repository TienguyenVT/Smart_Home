idf_component_register(
    SRCS
    "ssd1306.c"
    INCLUDE_DIRS "include"
    REQUIRES "driver" "water_data" "relay_control" "esp_driver_i2c"
)
