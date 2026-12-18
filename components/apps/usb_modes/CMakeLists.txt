idf_component_register(
  SRCS "usb_modes.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES cli files fatfs espressif__usb espressif__usb_host_msc app_core ui_theme sd_store espressif__esp_tinyusb esp_system freertos espressif__esp_lvgl_port)
