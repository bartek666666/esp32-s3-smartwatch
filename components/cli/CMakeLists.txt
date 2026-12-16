idf_component_register(
  SRCS "cli.c" "cli_cmds.c"
  INCLUDE_DIRS "."
  REQUIRES console
  PRIV_REQUIRES time_service qmi8658 heap)
