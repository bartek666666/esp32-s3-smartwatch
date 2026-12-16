idf_component_register(
  SRCS "launcher.c"
  INCLUDE_DIRS "."
  REQUIRES lvgl__lvgl ui_theme
  PRIV_REQUIRES espressif__esp_lvgl_port)
