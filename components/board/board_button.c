#include "board_button.h"
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_check.h"

#define POLL_MS         20
#define DEBOUNCE_POLLS  2   /* 40 ms stable */

static const char *TAG = "board_button";
static board_button_cb_t s_cb;

static void button_task(void *arg)
{
    int stable = 1, cnt = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        const int level = gpio_get_level(BOARD_BTN_BOOT);
        if (level == stable) {
            cnt = 0;
            continue;
        }
        if (++cnt >= DEBOUNCE_POLLS) {
            stable = level;
            cnt = 0;
            if (stable == 0 && s_cb) {
                s_cb();
            }
        }
    }
}

esp_err_t board_button_init(board_button_cb_t on_short_press)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_BTN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "gpio");
    s_cb = on_short_press;
    xTaskCreate(button_task, "button", 3072, NULL, 3, NULL);
    return ESP_OK;
}
