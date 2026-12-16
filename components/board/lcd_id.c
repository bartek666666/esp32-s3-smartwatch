/* Panel detection ported from smartwatch_v0.2 read_lcd_id_bsp.c (Waveshare). */
#include "lcd_id.h"
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

static void pins_output(uint64_t mask)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
}

static void d0_input(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = BIT64(BOARD_LCD_D0),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
}

static void send_byte(uint8_t dat)
{
    for (int i = 0; i < 8; i++) {
        gpio_set_level(BOARD_LCD_D0, (dat & 0x80) != 0);
        dat <<= 1;
        gpio_set_level(BOARD_LCD_PCLK, 0);
        gpio_set_level(BOARD_LCD_PCLK, 1);
    }
}

static uint8_t read_byte(void)
{
    uint8_t dat = 0;
    for (int i = 0; i < 8; i++) {
        gpio_set_level(BOARD_LCD_PCLK, 0);
        d0_input();
        esp_rom_delay_us(1);
        dat = (dat << 1) | gpio_get_level(BOARD_LCD_D0);
        pins_output(BIT64(BOARD_LCD_D0));
        gpio_set_level(BOARD_LCD_PCLK, 1);
        esp_rom_delay_us(1);
    }
    return dat;
}

uint8_t lcd_id_read(void)
{
    pins_output(BIT64(BOARD_LCD_CS) | BIT64(BOARD_LCD_PCLK) | BIT64(BOARD_LCD_D0) | BIT64(BOARD_LCD_D1) |
                BIT64(BOARD_LCD_D2) | BIT64(BOARD_LCD_D3) | BIT64(BOARD_LCD_RST));
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(BOARD_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    /* Same sequence as v0.2: no CS toggling, read command 0x03 + reg 0xDA */
    send_byte(0x03);
    send_byte(0x00);
    send_byte(0xDA);
    send_byte(0x00);
    uint8_t id = read_byte();
    ESP_LOGI("lcd_id", "0x%02x (%s)", id, id == LCD_ID_SH8601 ? "SH8601" : "CO5300/inny");
    return id;
}
