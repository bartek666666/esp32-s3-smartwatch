#include "pcf85063.h"
#include "esp_check.h"

#define PCF85063_ADDR       0x51
#define PCF85063_REG_SEC    0x04    /* seconds .. years, 7 registers */
#define PCF85063_OS_FLAG    0x80    /* in seconds register */
#define PCF85063_TIMEOUT_MS 50

static const char *TAG = "pcf85063";
static i2c_master_dev_handle_t s_dev;

static uint8_t bcd2bin(uint8_t v)
{
    return (v >> 4) * 10 + (v & 0x0F);
}

static uint8_t bin2bcd(uint8_t v)
{
    return ((v / 10) << 4) | (v % 10);
}

esp_err_t pcf85063_init(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = PCF85063_ADDR,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(bus, &cfg, &s_dev);
}

esp_err_t pcf85063_get_time(struct tm *utc)
{
    const uint8_t reg = PCF85063_REG_SEC;
    uint8_t r[7];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, r, sizeof(r), PCF85063_TIMEOUT_MS),
                        TAG, "read");
    if (r[0] & PCF85063_OS_FLAG) {
        return ESP_ERR_INVALID_STATE;
    }
    const struct tm t = {
        .tm_sec = bcd2bin(r[0] & 0x7F),
        .tm_min = bcd2bin(r[1] & 0x7F),
        .tm_hour = bcd2bin(r[2] & 0x3F),   /* 24 h mode */
        .tm_mday = bcd2bin(r[3] & 0x3F),
        .tm_wday = r[4] & 0x07,
        .tm_mon = bcd2bin(r[5] & 0x1F) - 1,
        .tm_year = bcd2bin(r[6]) + 100,    /* years since 1900 */
        .tm_isdst = 0,
    };
    if (t.tm_sec > 59 || t.tm_min > 59 || t.tm_hour > 23 || t.tm_mday < 1 || t.tm_mday > 31 ||
        t.tm_mon < 0 || t.tm_mon > 11) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *utc = t;
    return ESP_OK;
}

esp_err_t pcf85063_set_time(const struct tm *utc)
{
    ESP_RETURN_ON_FALSE(utc->tm_year >= 100 && utc->tm_year < 200, ESP_ERR_INVALID_ARG, TAG, "year out of range");
    const uint8_t buf[8] = {
        PCF85063_REG_SEC,
        bin2bcd(utc->tm_sec),              /* OS flag cleared */
        bin2bcd(utc->tm_min),
        bin2bcd(utc->tm_hour),
        bin2bcd(utc->tm_mday),
        utc->tm_wday & 0x07,
        bin2bcd(utc->tm_mon + 1),
        bin2bcd(utc->tm_year - 100),
    };
    return i2c_master_transmit(s_dev, buf, sizeof(buf), PCF85063_TIMEOUT_MS);
}
