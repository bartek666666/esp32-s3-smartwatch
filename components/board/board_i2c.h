#pragma once

#include "driver/i2c_master.h"

/* Creates the shared I2C master bus (idempotent). */
esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
