idf_component_register(
  SRCS "usb_modes.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme sd_store espressif__esp_tinyusb esp_system freertos espressif__esp_lvgl_port)
