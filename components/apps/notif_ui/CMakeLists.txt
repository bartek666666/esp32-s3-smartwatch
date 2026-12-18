idf_component_register(
  SRCS "notif_ui.c"
  INCLUDE_DIRS "."
  REQUIRES lvgl__lvgl
  PRIV_REQUIRES settings_store app_core ui_theme notifications ble_link espressif__esp_lvgl_port)
