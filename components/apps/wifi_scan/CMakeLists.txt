idf_component_register(
  SRCS "wifi_scan.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme wifi_link wifi_tools heap freertos espressif__esp_lvgl_port)
