idf_component_register(
  SRCS "settings_app.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES ui_theme settings_store time_service)
