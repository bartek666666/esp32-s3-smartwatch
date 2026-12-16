idf_component_register(
  SRCS "time_service.c"
  INCLUDE_DIRS "."
  REQUIRES esp_driver_i2c
  PRIV_REQUIRES pcf85063 freertos)
