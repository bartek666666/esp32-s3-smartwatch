idf_component_register(
  SRCS "ble_decode.c" "ble_finder.c" "trackers.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme ble_link notifications nvs_flash freertos)
