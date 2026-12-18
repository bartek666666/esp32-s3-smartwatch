idf_component_register(
  SRCS "main.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES mbedtls ble_link board app_core ui_theme settings_store time_service qmi8658 cli face_sun24 face_digital info settings notifications notif_ui music_remote music screen_power gadgetbridge wifi_link wifi_scan ble_scan sd_store files usb_modes wifi_tools ble_tools lan_tools hid_remote chrono alarms steps steps_app)
