idf_component_register(
  SRCS "launcher.c"
  INCLUDE_DIRS "."
  REQUIRES lvgl__lvgl
  PRIV_REQUIRES espressif__esp_lvgl_port)
