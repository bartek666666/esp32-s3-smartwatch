idf_component_register(
  SRCS "test_screen.c" "img_test_needle.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES time_service qmi8658)
