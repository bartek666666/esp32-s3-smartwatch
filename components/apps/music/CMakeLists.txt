idf_component_register(
  SRCS "music_app.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES ui_theme music_remote espressif__esp_lvgl_port)
