idf_component_register(
  SRCS "screen_power.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES board settings_store ui_theme freertos lvgl__lvgl espressif__esp_lvgl_port)
