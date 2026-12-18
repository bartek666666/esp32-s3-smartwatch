idf_component_register(
  SRCS "gadgetbridge.c" "gb_parse.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES ui_theme steps ble_link notifications music_remote time_service board cli heap freertos)
