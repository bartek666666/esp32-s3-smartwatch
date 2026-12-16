#pragma once

#include "esp_console.h"

/* USB Serial/JTAG REPL ("watch>"). Built-in commands: time, imu, heap. */
esp_err_t cli_start(void);

/* Modules (tools/apps) add their own commands - call before or after cli_start(). */
esp_err_t cli_register(const esp_console_cmd_t *cmd);
