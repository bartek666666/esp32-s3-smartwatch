/*
 * Minimal FT3168 driver (FocalTech, I2C 0x38).
 * The controller NAKs one transaction every ~3.7 s (internal calibration). A failed read must not be
 * reported as "released", otherwise LVGL sees spurious release/click during press or drag - so we retry
 * (reads once, writes up to 10x) and keep the last state on error. Factory thresholds are left untouched.
 */
#include "board_touch.h"
#include "board_i2c.h"
#include "board_pins.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FT3168_ADDR         0x38
#define FT3168_REG_MODE     0x00    /* 0 = normal operating mode */
#define FT3168_REG_POINTS   0x02    /* touch count, then XH XL YH YL */
#define FT3168_REG_G_CTRL   0x86    /* 0 = stay Active, no auto Monitor mode */
#define FT3168_REG_CHIP_ID  0xA3
#define FT3168_TIMEOUT_MS   20
#define FT3168_BOOT_WAIT_MS 1000

static const char *TAG = "board_touch";
static i2c_master_dev_handle_t s_dev;
static uint32_t s_err_cnt;

static esp_err_t ft3168_write(uint8_t reg, uint8_t val)
{
    const uint8_t buf[2] = {reg, val};
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 10 && err != ESP_OK; i++) {
        err = i2c_master_transmit(s_dev, buf, sizeof(buf), FT3168_TIMEOUT_MS);
        if (err != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    return err;
}

static esp_err_t ft3168_read(uint8_t reg, uint8_t *buf, size_t len)
{
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, FT3168_TIMEOUT_MS);
    if (err != ESP_OK) {
        err = i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, FT3168_TIMEOUT_MS);
    }
    return err;
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    static lv_indev_state_t last_state = LV_INDEV_STATE_RELEASED;
    static lv_point_t last_point;
    uint8_t buf[5];

    if (ft3168_read(FT3168_REG_POINTS, buf, sizeof(buf)) != ESP_OK) {
        if ((++s_err_cnt % 100) == 1) {
            ESP_LOGW(TAG, "Odczyt nieudany mimo ponowienia (razem: %lu)", (unsigned long)s_err_cnt);
        }
    } else if ((buf[0] & 0x0F) > 0) {
        int32_t x = ((buf[1] & 0x0F) << 8) | buf[2];
        int32_t y = ((buf[3] & 0x0F) << 8) | buf[4];
        last_point.x = x < BOARD_LCD_H_RES ? x : BOARD_LCD_H_RES - 1;
        last_point.y = y < BOARD_LCD_V_RES ? y : BOARD_LCD_V_RES - 1;
        last_state = LV_INDEV_STATE_PRESSED;
    } else {
        last_state = LV_INDEV_STATE_RELEASED;
    }
    data->point = last_point;
    data->state = last_state;
}

uint32_t board_touch_err_count(void)
{
    return s_err_cnt;
}

esp_err_t board_touch_init(lv_display_t *disp)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = FT3168_ADDR,
        .scl_speed_hz = BOARD_I2C_FREQ_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c_bus(), &cfg, &s_dev), TAG, "add device");
    /* FT3168 is still booting for a few hundred ms after the panel reset - wait until it answers */
    uint8_t id = 0;
    int waited_ms = 0;
    while (i2c_master_transmit_receive(s_dev, (const uint8_t[]){FT3168_REG_CHIP_ID}, 1, &id, 1,
                                       FT3168_TIMEOUT_MS) != ESP_OK && waited_ms < FT3168_BOOT_WAIT_MS) {
        vTaskDelay(pdMS_TO_TICKS(10));
        waited_ms += 10;
    }
    ESP_LOGI(TAG, "FT3168 odpowiada po %d ms (ID 0x%02X)", waited_ms, id);

    /* Both are optional (normal mode is the reset default) - right after boot the controller
     * may NAK writes for a while; touch must work anyway */
    if (ft3168_write(FT3168_REG_MODE, 0x00) != ESP_OK || ft3168_write(FT3168_REG_G_CTRL, 0x00) != ESP_OK) {
        ESP_LOGW(TAG, "Konfiguracja FT3168 odrzucona - działam na ustawieniach domyślnych");
    }

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);
    lv_indev_set_display(indev, disp);
    return ESP_OK;
}
