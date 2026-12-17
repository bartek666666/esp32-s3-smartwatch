idf_component_register(
  SRCS "info.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES ui_theme board time_service qmi8658 gadgetbridge wifi_link esp_app_format esp_timer heap)
