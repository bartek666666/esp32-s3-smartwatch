idf_component_register(
  SRCS "alarms.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES nvs_flash freertos time_service log)
