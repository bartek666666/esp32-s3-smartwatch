#include "board_button.h"
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_check.h"

#define POLL_MS         20
#define DEBOUNCE_POLLS  2   /* 40 ms stable */
#define LONG_MS         700
#define DOUBLE_MS       300 /* release -> second press */

static const char *TAG = "board_button";
static board_button_cb_t s_cb;
static volatile bool s_long, s_double;

static void emit(board_button_event_t ev)
{
    if (s_cb) {
        s_cb(ev);
    }
}

static void button_task(void *arg)
{
    int stable = 1, cnt = 0;
    TickType_t pressed_at = 0, released_at = 0;
    bool consumed = false;              /* this press already produced its event */
    bool pending = false;               /* first click waiting for a possible second one */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        const TickType_t now = xTaskGetTickCount();
        const int level = gpio_get_level(BOARD_BTN_BOOT);
        if (level != stable && ++cnt >= DEBOUNCE_POLLS) {
            stable = level;
            cnt = 0;
            if (stable == 0) {          /* pressed */
                pressed_at = now;
                consumed = false;
                if (!s_long && !s_double) {
                    consumed = true;
                    emit(BOARD_BUTTON_SHORT);
                }
            } else if (!consumed) {     /* released */
                if (!s_double) {
                    emit(BOARD_BUTTON_SHORT);
                } else if (pending) {
                    pending = false;
                    emit(BOARD_BUTTON_DOUBLE);
                } else {
                    pending = true;
                    released_at = now;
                }
            }
        } else if (level == stable) {
            cnt = 0;
        }
        if (stable == 0 && !consumed && s_long && now - pressed_at >= pdMS_TO_TICKS(LONG_MS)) {
            consumed = true;
            pending = false;
            emit(BOARD_BUTTON_LONG);
        }
        if (pending && stable == 1 && now - released_at >= pdMS_TO_TICKS(DOUBLE_MS)) {
            pending = false;
            emit(BOARD_BUTTON_SHORT);
        }
    }
}

esp_err_t board_button_init(board_button_cb_t cb)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_BTN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "gpio");
    s_cb = cb;
    xTaskCreate(button_task, "button", 3072, NULL, 3, NULL);
    return ESP_OK;
}

void board_button_set_gestures(bool long_press, bool double_press)
{
    s_long = long_press;
    s_double = double_press;
}
