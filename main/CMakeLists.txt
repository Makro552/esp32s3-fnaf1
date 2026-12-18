idf_component_register(SRCS "main.c" "lcd.c" "input.c" "audio.c" "fnaf_assets.c" "fnaf_engine.c" "renderer.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_spi esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_gptimer esp_timer esp_partition esp_psram nvs_flash)
