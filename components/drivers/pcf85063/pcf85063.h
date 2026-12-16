#pragma once

#include <time.h>
#include "driver/i2c_master.h"

/* NXP PCF85063 RTC (I2C 0x51). Stores UTC, years 2000-2099. */
esp_err_t pcf85063_init(i2c_master_bus_handle_t bus);

/* ESP_ERR_INVALID_STATE: oscillator stopped (OS flag) - time unreliable.
 * ESP_ERR_INVALID_RESPONSE: registers hold out-of-range values. Never returns garbage as valid time. */
esp_err_t pcf85063_get_time(struct tm *utc);

/* Writing the seconds register also clears the OS flag. */
esp_err_t pcf85063_set_time(const struct tm *utc);
