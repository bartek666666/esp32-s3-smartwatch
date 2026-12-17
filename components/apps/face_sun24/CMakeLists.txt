idf_component_register(
  SRCS "face_sun24.c" "img_needle_hour.c" "img_needle_min.c" "img_needle_sec.c"
  INCLUDE_DIRS "."
  REQUIRES app_core
  PRIV_REQUIRES ui_theme sun_calc time_service settings_store notif_ui)
