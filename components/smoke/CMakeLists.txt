idf_component_register(SRCS smoke_index.c smoke.c max30105.c INCLUDE_DIRS include
                       PRIV_REQUIRES esp_driver_gpio esp_driver_i2c freertos log)
