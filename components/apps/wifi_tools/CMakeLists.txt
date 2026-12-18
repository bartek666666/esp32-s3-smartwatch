idf_component_register(
  SRCS "ap_finder.c" "channels.c" "probe.c" "attacks.c" "sniff.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme wifi_link esp_wifi freertos sd_store oui notifications heap)
