idf_component_register(
  SRCS "main.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES board app_core time_service qmi8658 cli test_screen)
