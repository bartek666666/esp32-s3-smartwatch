file(GLOB font_srcs "fonts/*.c")
idf_component_register(
  SRCS "ui_theme.c" ${font_srcs}
  INCLUDE_DIRS "."
  REQUIRES lvgl__lvgl)
