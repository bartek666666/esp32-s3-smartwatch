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
#include "esp_timer.h"
#include "esp_console.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FT3168_ADDR         0x38
#define FT3168_REG_MODE     0x00    /* 0 = normal operating mode */
#define FT3168_REG_POINTS   0x02    /* touch count, then XH XL YH YL */
#define FT3168_REG_G_CTRL   0x86    /* 0 = stay Active, no auto Monitor mode */
#define FT3168_REG_CHIP_ID  0xA3
#define FT3168_REG_POWER_MODE   0xA5    /* 0 = Active */
#define KEEP_ACTIVE_US          (60 * 1000000LL)
#define FT3168_REG_MONITOR_TIME 0x87    /* s without touch before Monitor mode (scan every ~4 s), reset 10 */
#define FT3168_TIMEOUT_MS   20
#define FT3168_BOOT_WAIT_MS 1000

static const char *TAG = "board_touch";
static i2c_master_dev_handle_t s_dev;
static uint32_t s_err_cnt;
static lv_indev_t *s_indev;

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

    static int64_t gap_start;           /* first failed read of the current gap, 0 = none */
    static uint32_t gap_reads;
    static esp_err_t gap_err;
    const esp_err_t err = ft3168_read(FT3168_REG_POINTS, buf, sizeof(buf));
    if (err != ESP_OK) {
        s_err_cnt++;
        if (!gap_start) {
            gap_start = esp_timer_get_time();
            gap_reads = 0;
            gap_err = err;
        }
        gap_reads++;
    } else if (gap_start) {
        ESP_LOGW(TAG, "przerwa %lld ms od %lld ms (%lu odczytów, %s), razem błędów %lu",
                 (esp_timer_get_time() - gap_start) / 1000, gap_start / 1000, (unsigned long)gap_reads,
                 esp_err_to_name(gap_err), (unsigned long)s_err_cnt);
        gap_start = 0;
        /* It answered from Monitor mode (it wakes for one scan every ~4 s): this is the only moment
           it takes writes - push the Active->Monitor timeout to the maximum. One try, no waiting. */
        const uint8_t w[2] = {FT3168_REG_MONITOR_TIME, 0xFF};
        const esp_err_t werr = i2c_master_transmit(s_dev, w, sizeof(w), FT3168_TIMEOUT_MS);
        ESP_LOGI(TAG, "czas do trybu monitor = 255 s: %s", esp_err_to_name(werr));
    }
    static int64_t last_keep;
    if (err == ESP_OK && esp_timer_get_time() - last_keep > KEEP_ACTIVE_US) {
        /* Monitor mode comes after FT3168_REG_MONITOR_TIME s without touch (max 255): asking for
           Active mode every minute while it still answers may restart that count */
        last_keep = esp_timer_get_time();
        const uint8_t w[2] = {FT3168_REG_POWER_MODE, 0x00};
        i2c_master_transmit(s_dev, w, sizeof(w), FT3168_TIMEOUT_MS);
    }
    if (err != ESP_OK) {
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

/* tp | tp REG VAL: dump the FT3168 control registers / write one (hex) */
static int cmd_tp(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "poll") == 0) {
        lvgl_port_lock(0);
        lv_timer_set_period(lv_indev_get_read_timer(s_indev), atoi(argv[2]));
        lvgl_port_unlock();
        printf("odpytywanie co %d ms\n", atoi(argv[2]));
        return 0;
    }
    if (argc >= 3) {
        const uint8_t reg = strtoul(argv[1], NULL, 16), val = strtoul(argv[2], NULL, 16);
        printf("zapis 0x%02X=0x%02X: %s\n", reg, val, esp_err_to_name(ft3168_write(reg, val)));
    }
    static const uint8_t REGS[] = {0x00, 0x80, 0x81, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8B, 0x8C, 0x8D,
                                   0x8E, 0xA0, 0xA1, 0xA3, 0xA4, 0xA5, 0xA6, 0xA8, 0xAF};
    for (size_t i = 0; i < sizeof(REGS); i++) {
        uint8_t v = 0;
        const esp_err_t err = ft3168_read(REGS[i], &v, 1);
        printf("0x%02X = 0x%02X%s\n", REGS[i], v, err == ESP_OK ? "" : " (błąd)");
    }
    return 0;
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

    static const esp_console_cmd_t cmd = {.command = "tp", .help = "Rejestry FT3168: tp [REG VAL]", .func = cmd_tp};
    esp_console_cmd_register(&cmd);

    lv_indev_t *indev = lv_indev_create();
    s_indev = indev;
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);
    lv_indev_set_display(indev, disp);
    return ESP_OK;
}
