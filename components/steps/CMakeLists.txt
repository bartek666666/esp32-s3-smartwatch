idf_component_register(
  SRCS "steps.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES qmi8658 time_service nvs_flash freertos cli log)
