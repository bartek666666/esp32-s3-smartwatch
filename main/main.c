#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "board_i2c.h"
#include "board_display.h"
#include "launcher.h"
#include "test_screen.h"

static const char *TAG = "main";

static void heap_log_task(void *arg)
{
    for (;;) {
        ESP_LOGI(TAG, "heap internal: %u (min %u), PSRAM: %u (min %u)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_i2c_init());
    ESP_ERROR_CHECK(board_display_init());

    launcher_register(&test_screen_app);
    launcher_start();

    xTaskCreate(heap_log_task, "heap_log", 3072, NULL, 1, NULL);
}
