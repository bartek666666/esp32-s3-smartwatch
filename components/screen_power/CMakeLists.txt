idf_component_register(
  SRCS "screen_power.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES board settings_store lvgl__lvgl espressif__esp_lvgl_port)
