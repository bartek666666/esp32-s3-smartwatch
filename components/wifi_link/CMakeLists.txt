idf_component_register(
  SRCS "wifi_link.c"
  INCLUDE_DIRS "."
  REQUIRES esp_wifi
  PRIV_REQUIRES esp_netif esp_event nvs_flash lwip time_service cli heap freertos)
