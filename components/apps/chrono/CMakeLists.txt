idf_component_register(
  SRCS "stopwatch.c" "timer.c" "alarm_app.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES alarms app_core ui_theme esp_timer espressif__esp_lvgl_port)
