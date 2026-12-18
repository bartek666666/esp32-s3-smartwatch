idf_component_register(
  SRCS "launcher.c" "quick_menu.c" "tool_view.c" "ring_kb.c" "gauge.c" "alert.c" "ring_picker.c"
  INCLUDE_DIRS "."
  REQUIRES lvgl__lvgl ui_theme
  PRIV_REQUIRES espressif__esp_lvgl_port heap screen_power)
