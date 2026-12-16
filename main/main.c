#include "esp_log.h"

#include "board_i2c.h"
#include "board_display.h"
#include "time_service.h"
#include "qmi8658.h"
#include "launcher.h"
#include "cli.h"
#include "test_screen.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_ERROR_CHECK(board_i2c_init());
    time_service_init(board_i2c_bus());          /* failure is logged; UI shows --:-- */
    if (!qmi8658_init(board_i2c_bus())) {
        ESP_LOGE(TAG, "IMU QMI8658 nie odpowiada");
    }
    ESP_ERROR_CHECK(board_display_init());

    launcher_register(&test_screen_app);
    launcher_start();

    ESP_ERROR_CHECK(cli_start());
}
