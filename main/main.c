#include "board_i2c.h"
#include "board_display.h"
#include "board_button.h"
#include "time_service.h"
#include "qmi8658.h"
#include "ui_theme.h"
#include "launcher.h"
#include "cli.h"
#include "face_sun24.h"
#include "test_screen.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* bench: scroll the carousel back and forth (perf data goes to the LVGL perf monitor) */
static int cmd_bench(int argc, char **argv)
{
    for (int i = 0; i < 6; i++) {
        launcher_scroll_to(i % 2 == 0 ? 1 : 0);
        vTaskDelay(pdMS_TO_TICKS(700));
    }
    return 0;
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_i2c_init());
    time_service_init(board_i2c_bus());          /* failure is logged; UI shows --:-- */
    qmi8658_init_async(board_i2c_bus());
    ESP_ERROR_CHECK(board_display_init());

    ui_theme_init();
    launcher_register(&face_sun24_app);          /* home */
    launcher_register(&test_screen_app);
    launcher_start();
    ESP_ERROR_CHECK(board_button_init(launcher_home));

    static const esp_console_cmd_t bench = {.command = "bench", .help = "Przewijanie karuzeli (pomiar FPS)", .func = cmd_bench};
    cli_register(&bench);
    ESP_ERROR_CHECK(cli_start());
}
