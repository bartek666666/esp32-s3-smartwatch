#include "cli.h"
#include "esp_log.h"

void cli_register_builtin(void);

static const char *TAG = "cli";

esp_err_t cli_register(const esp_console_cmd_t *cmd)
{
    return esp_console_cmd_register(cmd);
}

esp_err_t cli_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "watch>";
    repl_cfg.max_cmdline_length = 128;
    const esp_console_dev_usb_serial_jtag_config_t dev_cfg = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();

    esp_err_t err = esp_console_new_repl_usb_serial_jtag(&dev_cfg, &repl_cfg, &repl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "REPL: %s", esp_err_to_name(err));
        return err;
    }
    esp_console_register_help_command();
    cli_register_builtin();
    return esp_console_start_repl(repl);
}
