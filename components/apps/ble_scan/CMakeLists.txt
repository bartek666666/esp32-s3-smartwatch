idf_component_register(
  SRCS "ble_scan.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme ble_link sd_store heap freertos)
