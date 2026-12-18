idf_component_register(
  SRCS "sd_store.c"
  INCLUDE_DIRS "."
  REQUIRES esp_common sdmmc
  PRIV_REQUIRES board fatfs sdmmc esp_driver_sdmmc vfs)
