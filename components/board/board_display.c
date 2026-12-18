#include "board_display.h"
#include "board_pins.h"
#include "board_touch.h"
#include "lcd_id.h"

#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "esp_lvgl_port.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "board_display";

#define LCD_HOST            SPI2_HOST
#define LCD_BUF_LINES       32      /* x3 (double buffer + rotation) in internal DMA RAM; 46 left ~2 KB free during NTP */
#define LCD_CO5300_X_GAP    6
#define LVGL_TASK_STACK     (64 * 1024)

/* Init sequences from smartwatch_v0.2 (Waveshare) */
static const sh8601_lcd_init_cmd_t sh8601_init_cmds[] = {
    {0x11, (uint8_t []){0x00}, 0, 120},
    {0x44, (uint8_t []){0x01, 0xD1}, 2, 0},
    {0x35, (uint8_t []){0x00}, 1, 0},
    {0x53, (uint8_t []){0x20}, 1, 10},
    {0x51, (uint8_t []){0x00}, 1, 10},
    {0x29, (uint8_t []){0x00}, 0, 10},
    {0x51, (uint8_t []){0xFF}, 1, 0},
};

static const sh8601_lcd_init_cmd_t co5300_init_cmds[] = {
    {0x11, (uint8_t []){0x00}, 0, 80},
    {0xC4, (uint8_t []){0x80}, 1, 0},
    {0x53, (uint8_t []){0x20}, 1, 1},
    {0x63, (uint8_t []){0xFF}, 1, 1},
    {0x51, (uint8_t []){0x00}, 1, 1},
    {0x29, (uint8_t []){0x00}, 0, 10},
    {0x51, (uint8_t []){0xFF}, 1, 0},
};

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static lv_display_t *s_disp;

/* SH8601/CO5300 accept only even start and odd end coordinates */
static void lcd_rounder_cb(lv_area_t *area)
{
    area->x1 = (area->x1 >> 1) << 1;
    area->y1 = (area->y1 >> 1) << 1;
    area->x2 = ((area->x2 >> 1) << 1) + 1;
    area->y2 = ((area->y2 >> 1) << 1) + 1;
}

static esp_err_t lcd_init(esp_lcd_panel_handle_t *out_panel)
{
    const gpio_config_t pwr = {
        .pin_bit_mask = 1ULL << BOARD_LCD_PWREN,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&pwr), TAG, "PWREN");
    gpio_set_level(BOARD_LCD_PWREN, 1);

    const uint8_t id = lcd_id_read();
    const bool is_sh8601 = (id == LCD_ID_SH8601);

    const spi_bus_config_t bus = SH8601_PANEL_BUS_QSPI_CONFIG(BOARD_LCD_PCLK, BOARD_LCD_D0, BOARD_LCD_D1,
                                                              BOARD_LCD_D2, BOARD_LCD_D3,
                                                              BOARD_LCD_H_RES * BOARD_LCD_V_RES * 2);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");

    /* Flush-done callback is registered by esp_lvgl_port */
    const esp_lcd_panel_io_spi_config_t io_cfg = SH8601_PANEL_IO_QSPI_CONFIG(BOARD_LCD_CS, NULL, NULL);
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io), TAG, "panel io");

    sh8601_vendor_config_t vendor = {
        .init_cmds = is_sh8601 ? sh8601_init_cmds : co5300_init_cmds,
        .init_cmds_size = is_sh8601 ? sizeof(sh8601_init_cmds) / sizeof(sh8601_init_cmds[0])
                                    : sizeof(co5300_init_cmds) / sizeof(co5300_init_cmds[0]),
        .flags = {
            .use_qspi_interface = 1,
        },
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_sh8601(s_io, &panel_cfg, &panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
    if (!is_sh8601) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, LCD_CO5300_X_GAP, 0), TAG, "gap");
    }
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "disp on");

    s_panel = panel;
    *out_panel = panel;
    return ESP_OK;
}

esp_err_t board_display_init(void)
{
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(lcd_init(&panel), TAG, "lcd");

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = LVGL_TASK_STACK;
    /* LVGL task never touches flash (NVS, radio init) - PSRAM stack is safe */
    port_cfg.task_stack_caps = MALLOC_CAP_SPIRAM;
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl port");

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = s_io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_H_RES * LCD_BUF_LINES,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .rounder_cb = lcd_rounder_cb,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = 1,
            .sw_rotate = 1,
            .swap_bytes = 1,
        },
    };
    s_disp = lvgl_port_add_disp(&disp_cfg);
    ESP_RETURN_ON_FALSE(s_disp, ESP_FAIL, TAG, "lvgl display");

    lvgl_port_lock(0);
    lv_display_set_rotation(s_disp, LV_DISPLAY_ROTATION_270);  /* same orientation as v0.2 */
    esp_err_t err = board_touch_init(s_disp);
    lvgl_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Dotyk FT3168 nie wystartował: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

lv_display_t *board_display_get(void)
{
    return s_disp;
}

void board_display_set_brightness(uint8_t level)
{
    /* QSPI write: opcode 0x02, cmd 0x51 (write display brightness) */
    const int cmd = (0x02 << 24) | (0x51 << 8);
    esp_lcd_panel_io_tx_param(s_io, cmd, &level, 1);
}

void board_display_set_on(bool on)
{
    esp_lcd_panel_disp_on_off(s_panel, on);
}
