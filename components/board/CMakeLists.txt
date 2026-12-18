idf_component_register(
  SRCS "board_i2c.c" "board_display.c" "lcd_id.c" "board_touch.c" "board_button.c" "board_battery.c" "board_cpu_idle.c" "board_lv_mem.c"
  INCLUDE_DIRS "."
  REQUIRES esp_driver_i2c esp_lcd esp_timer freertos lvgl__lvgl espressif__esp_lvgl_port
  PRIV_REQUIRES console heap esp_driver_gpio esp_driver_spi esp_adc espressif__esp_lcd_sh8601)

# lv_os_get_idle_percent() is referenced only from liblvgl - force the linker to keep it
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_os_get_idle_percent")
# LVGL heap hooks (LV_USE_CUSTOM_MALLOC) are referenced only from liblvgl as well
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
