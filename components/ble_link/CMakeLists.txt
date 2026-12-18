idf_component_register(
  SRCS "ble_link.c" "ble_hid.c"
  INCLUDE_DIRS "."
  REQUIRES esp_common
  PRIV_REQUIRES bt heap freertos cli)
