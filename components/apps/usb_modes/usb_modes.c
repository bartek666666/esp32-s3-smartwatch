#include "usb_modes.h"
#include "sd_store.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "tinyusb.h"
#include "tusb_msc_storage.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "usb";
static bool s_active;                   /* PHY taken over: only a restart brings the console back */
static lv_obj_t *s_info;

static void set_info(const char *text)
{
    lvgl_port_lock(0);
    if (s_info) {
        lv_label_set_text(s_info, text);
    }
    lvgl_port_unlock();
}

/* TinyUSB setup in its own task (INTERNAL stack; the LVGL task runs on PSRAM) */
static void disk_task(void *arg)
{
    sdmmc_card_t *card = sd_store_take_card();
    esp_err_t err = card ? ESP_OK : ESP_ERR_NOT_FOUND;
    /* esp_tinyusb 1.x: this IDF snapshot (6.1-dev, Nov 2025) has the old esp_vfs_fat_register, 2.x/3.x don't build */
    if (err == ESP_OK) {
        const tinyusb_msc_sdmmc_config_t st = {.card = card};
        err = tinyusb_msc_storage_init_sdmmc(&st);      /* not mounted locally = exposed to the host */
    }
    if (err == ESP_OK) {
        const tinyusb_config_t cfg = {0};               /* descriptors from Kconfig (MSC) */
        err = tinyusb_driver_install(&cfg);
    }
    ESP_LOGI(TAG, "tryb dysku: %s", esp_err_to_name(err));
    set_info(err == ESP_OK ? "PODŁĄCZ DO KOMPUTERA\n\nkarta SD widoczna jako dysk\n\n" LV_SYMBOL_CLOSE " / BOOT = koniec (restart)"
             : "BŁĄD: brak karty lub USB");
    vTaskDelete(NULL);
}

static void act_start(void)
{
    if (s_active) {
        return;
    }
    if (!sd_store_ready()) {
        tool_view_toast("BRAK KARTY SD", TOOL_TOAST_ERR);
        return;
    }
    s_active = true;
    set_info("URUCHAMIANIE...");
    xTaskCreate(disk_task, "usb_disk", 4096, NULL, 5, NULL);
}

static void on_close(void)
{
    s_info = NULL;
    if (s_active) {
        esp_restart();                  /* give the USB PHY back to the console / flasher */
    }
}

void usb_disk_open(void)
{
    lv_obj_t *c = tool_view_open_custom("DYSK USB", on_close);
    tool_view_set_status("KARTA SD JAKO PENDRIVE");
    s_info = ui_theme_label(c, &font_hud_18, ui_pal.secondary,
                            "Zegarek pokaże kartę SD\nw komputerze jak pendrive.\n\n"
                            "Na czas trybu konsola USB\ni pliki na zegarku są\nniedostępne. Koniec = restart.");
    lv_obj_set_style_text_align(s_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_info);
    tool_view_add_action("START", act_start);
}
