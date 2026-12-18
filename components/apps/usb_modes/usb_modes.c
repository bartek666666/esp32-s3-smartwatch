#include "usb_modes.h"
#include "sd_store.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "tinyusb.h"
#include "tusb_msc_storage.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_system.h"
#include "files.h"
#include "cli.h"
#include <stdarg.h>
#include <unistd.h>
#include "usb/usb_host.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define USB_MOUNT   "/usb"
#define USB_LOG     SD_STORE_ROOT "/logi/usb.log"   /* no console in host mode: logs go to the card */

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
    set_info(err == ESP_OK ? TR("PODŁĄCZ DO KOMPUTERA\n\nkarta SD widoczna jako dysk\n\n" LV_SYMBOL_CLOSE " / BOOT = koniec (restart)",
                                "CONNECT TO A COMPUTER\n\nthe SD card shows up as a drive\n\n" LV_SYMBOL_CLOSE " / BOOT = end (restart)")
             : TR("BŁĄD: brak karty lub USB", "ERROR: no card or USB"));
    vTaskDelete(NULL);
}

static void act_start(void)
{
    if (s_active) {
        return;
    }
    if (!sd_store_ready()) {
        tool_view_toast(TR("BRAK KARTY SD", "NO SD CARD"), TOOL_TOAST_ERR);
        return;
    }
    s_active = true;
    set_info(TR("URUCHAMIANIE...", "STARTING..."));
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
    lv_obj_t *c = tool_view_open_custom(TR("DYSK USB", "USB DISK"), on_close);
    tool_view_set_status(TR("KARTA SD JAKO PENDRIVE", "SD CARD AS A USB DRIVE"));
    s_info = ui_theme_label(c, &font_hud_18, ui_pal.secondary,
                            TR("Zegarek pokaże kartę SD\nw komputerze jak pendrive.\n\n"
                            "Na czas trybu konsola USB\ni pliki na zegarku są\nniedostępne. Koniec = restart.", "The watch shows its SD card\nto a computer as a USB drive.\n\n" "While active, the USB console\nand files on the watch are\nunavailable. End = restart."));
    lv_obj_set_style_text_align(s_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_info);
    tool_view_add_action("START", act_start);
}

/* ---------- PENDRIVE: the watch as USB host, a flash drive mounted at /usb ----------
 * usb ~1.1 / usb_host_msc ~1.2: newer ones need IDF parts our 6.1-dev snapshot doesn't have.
 * The port gives no 5 V: the drive is powered by a hub / Y cable (hubs: CONFIG_USB_HOST_HUBS_SUPPORTED). */

static QueueHandle_t s_msc_events;
static msc_host_device_handle_t s_drive;
static msc_host_vfs_handle_t s_vfs;
static volatile bool s_mounted;
static bool s_to_files;                 /* pendrive view closed by opening the file browser */
static char s_drive_text[160];

static FILE *s_log;
static vprintf_like_t s_prev_vprintf;

static int log_to_sd(const char *fmt, va_list ap)
{
    if (s_log) {
        va_list copy;
        va_copy(copy, ap);
        vfprintf(s_log, fmt, copy);
        va_end(copy);
        fflush(s_log);
        fsync(fileno(s_log));           /* the mode ends with a restart, not fclose */
    }
    return s_prev_vprintf(fmt, ap);
}

static void log_start(void)
{
    if (sd_store_ready() && (s_log = fopen(USB_LOG, "w")) != NULL) {
        s_prev_vprintf = esp_log_set_vprintf(log_to_sd);
    }
}

/* usblog: print the log of the last PENDRIVE session */
static int cmd_usblog(int argc, char **argv)
{
    FILE *f = fopen(USB_LOG, "r");
    if (!f) {
        printf("brak %s\n", USB_LOG);
        return 0;
    }
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        fputs(line, stdout);
    }
    fclose(f);
    return 0;
}

static void usb_lib_task(void *arg)
{
    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        ESP_LOGI(TAG, "zdarzenia hosta: 0x%lx", (unsigned long)flags);
    }
}

static void msc_event_cb(const msc_host_event_t *event, void *arg)
{
    xQueueSend(s_msc_events, event, 0);
}

static void wide_to_ascii(const wchar_t *w, char *out, size_t size)
{
    size_t i = 0;
    for (; w[i] && i < size - 1; i++) {
        out[i] = w[i] < 0x80 ? (char)w[i] : '?';
    }
    out[i] = '\0';
}

static void drive_connected(uint8_t address)
{
    esp_err_t err = msc_host_install_device(address, &s_drive);
    if (err == ESP_OK) {
        const esp_vfs_fat_mount_config_t mc = {.format_if_mount_failed = false, .max_files = 4};
        err = msc_host_vfs_register(s_drive, USB_MOUNT, &mc, &s_vfs);
    }
    msc_host_device_info_t info = {0};
    if (s_drive) {
        msc_host_get_device_info(s_drive, &info);
    }
    char vendor[32], product[32];
    wide_to_ascii(info.iManufacturer, vendor, sizeof(vendor));
    wide_to_ascii(info.iProduct, product, sizeof(product));
    const uint64_t mb = (uint64_t)info.sector_count * info.sector_size >> 20;
    ESP_LOGI(TAG, "pendrive %04X:%04X %s %s, %llu MB: %s", info.idVendor, info.idProduct, vendor, product,
             (unsigned long long)mb, esp_err_to_name(err));
    s_mounted = err == ESP_OK;
    snprintf(s_drive_text, sizeof(s_drive_text), "%s\n%s\n%llu MB\n\n%s", vendor[0] ? vendor : "?", product,
             (unsigned long long)mb, s_mounted ? TR("PLIKI = przeglądaj", "FILES = browse") : TR("BŁĄD: brak systemu FAT?", "ERROR: no FAT file system?"));
    set_info(s_drive_text);
}

static void drive_disconnected(void)
{
    s_mounted = false;
    if (s_vfs) {
        msc_host_vfs_unregister(s_vfs);
        s_vfs = NULL;
    }
    if (s_drive) {
        msc_host_uninstall_device(s_drive);
        s_drive = NULL;
    }
    ESP_LOGI(TAG, "pendrive odłączony");
    snprintf(s_drive_text, sizeof(s_drive_text), TR("ODŁĄCZONO\n\nPODŁĄCZ PENDRIVE", "DISCONNECTED\n\nPLUG IN A FLASH DRIVE"));
    set_info(s_drive_text);
}

static void pendrive_task(void *arg)
{
    log_start();
    /* enumeration details are DEBUG: build with CONFIG_LOG_MAXIMUM_LEVEL_DEBUG to see them */
    static const char *const USB_TAGS[] = {"USBH", "HUB", "ENUM", "EXT_HUB", "EXT_PORT", "USB_HOST", "msc_host"};
    for (size_t i = 0; i < sizeof(USB_TAGS) / sizeof(USB_TAGS[0]); i++) {
        esp_log_level_set(USB_TAGS[i], ESP_LOG_DEBUG);
    }
    s_msc_events = xQueueCreate(4, sizeof(msc_host_event_t));
    const usb_host_config_t hc = {.intr_flags = ESP_INTR_FLAG_LOWMED};      /* level 1 alone may be taken (BLE, WiFi, LCD) */
    const char *step = "usb_host_install";
    esp_err_t err = usb_host_install(&hc);
    if (err == ESP_OK) {
        step = "msc_host_install";
        xTaskCreate(usb_lib_task, "usb_lib", 4096, NULL, 6, NULL);
        const msc_host_driver_config_t mc = {
            .create_backround_task = true, .task_priority = 5, .stack_size = 4096, .core_id = tskNO_AFFINITY,
            .callback = msc_event_cb,
        };
        err = msc_host_install(&mc);
    }
    ESP_LOGI(TAG, "host USB: %s", esp_err_to_name(err));
    if (err != ESP_OK) {
        snprintf(s_drive_text, sizeof(s_drive_text), TR("BŁĄD HOSTA USB\n\n%s\n%s (0x%x)", "USB HOST ERROR\n\n%s\n%s (0x%x)"), step, esp_err_to_name(err), err);
        set_info(s_drive_text);
        vTaskDelete(NULL);
    }
    set_info(s_drive_text);
    msc_host_event_t ev;
    for (;;) {
        if (xQueueReceive(s_msc_events, &ev, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (ev.event == MSC_DEVICE_CONNECTED) {
            drive_connected(ev.device.address);
        } else if (ev.event == MSC_DEVICE_DISCONNECTED) {
            drive_disconnected();
        }
    }
}

static void pendrive_build(void);

static void pendrive_back(void)
{
    pendrive_build();                   /* from the file browser back to the drive view */
}

static void act_pendrive_start(void)
{
    if (s_active) {
        return;
    }
    s_active = true;
    strlcpy(s_drive_text, TR("PODŁĄCZ PENDRIVE\n(przez zasilany hub / kabel Y)",
                             "PLUG IN A FLASH DRIVE\n(via a powered hub / Y cable)"), sizeof(s_drive_text));
    set_info(TR("URUCHAMIANIE HOSTA USB...", "STARTING USB HOST..."));
    xTaskCreate(pendrive_task, "usb_pendrive", 4096, NULL, 5, NULL);
}

static void act_pendrive_files(void)
{
    if (!s_mounted) {
        tool_view_toast(TR("BRAK PENDRIVE'A", "NO FLASH DRIVE"), TOOL_TOAST_ERR);
        return;
    }
    s_to_files = true;
    files_open_at(USB_MOUNT, TR("PENDRIVE", "FLASH DRIVE"), pendrive_back);
}

static void pendrive_on_close(void)
{
    s_info = NULL;
    if (s_to_files) {
        s_to_files = false;
    } else if (s_active) {
        esp_restart();                  /* give the USB PHY back to the console / flasher */
    }
}

static void pendrive_build(void)
{
    lv_obj_t *c = tool_view_open_custom(TR("PENDRIVE", "FLASH DRIVE"), pendrive_on_close);
    tool_view_set_status(s_active ? TR("HOST USB", "USB HOST") : TR("ZEGAREK CZYTA PENDRIVE", "WATCH READS A FLASH DRIVE"));
    s_info = ui_theme_label(c, &font_hud_18, ui_pal.secondary,
                            s_active ? s_drive_text
                            : TR("Pendrive przez zasilany hub\nalbo kabel Y (zegarek nie\ndaje 5 V).\n\n"
                              "Na czas trybu konsola USB\njest wyłączona. Koniec = restart.", "Flash drive via a powered hub\nor a Y cable (the watch gives\nno 5 V).\n\n" "While active, the USB console\nis off. End = restart."));
    lv_obj_set_style_text_align(s_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_info);
    tool_view_add_action("START", act_pendrive_start);
    tool_view_add_action(TR("PLIKI", "FILES"), act_pendrive_files);
}

void usb_pendrive_open(void)
{

    if (s_active && !s_msc_events) {
        tool_view_toast(TR("TRYB DYSKU AKTYWNY", "DISK MODE ACTIVE"), TOOL_TOAST_ERR);
        return;
    }
    pendrive_build();
}

void usb_modes_init(void)
{
    static const esp_console_cmd_t cmd = {.command = "usblog", .help = "Log ostatniego trybu PENDRIVE",
                                          .func = cmd_usblog};
    cli_register(&cmd);
}
