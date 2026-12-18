idf_component_register(
  SRCS "face_digital.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES ui_theme sun_calc time_service settings_store notif_ui board alarms steps)
