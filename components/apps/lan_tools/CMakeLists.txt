idf_component_register(
  SRCS "lan_scan.c" "lan_names.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES app_core ui_theme wifi_link esp_wifi esp_netif lwip sd_store oui heap freertos espressif__esp_lvgl_port)
