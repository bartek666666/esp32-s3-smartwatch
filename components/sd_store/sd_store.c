#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "sd_store.h"
#include "board_pins.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"

static const char *TAG = "sd";
static sdmmc_card_t *s_card;
static bool s_ready;

static sdmmc_host_t host_config(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    return host;
}

static sdmmc_slot_config_t slot_config(void)
{
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = BOARD_SD_CLK;
    slot.cmd = BOARD_SD_CMD;
    slot.d0 = BOARD_SD_D0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    return slot;
}

esp_err_t sd_store_init(void)
{
    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    const sdmmc_host_t host = host_config();
    const sdmmc_slot_config_t slot = slot_config();
    const esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_STORE_ROOT, &host, &slot, &mount, &s_card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "brak karty / montaż nieudany: %s", esp_err_to_name(err));
        s_card = NULL;
        return err;
    }
    s_ready = true;
    ESP_LOGI(TAG, "karta %s, %llu MB", s_card->cid.name,
             (unsigned long long)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024));
    return ESP_OK;
}

bool sd_store_ready(void)
{
    return s_ready;
}

bool sd_store_space(uint64_t *total, uint64_t *free_bytes)
{
    return s_ready && esp_vfs_fat_info(SD_STORE_ROOT, total, free_bytes) == ESP_OK;
}

FILE *sd_store_csv_open(const char *prefix, const char *header, char *path_out)
{
    if (!s_ready) {
        return NULL;
    }
    mkdir(SD_STORE_ROOT "/logi", 0775);
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    char path[64];
    snprintf(path, sizeof(path), SD_STORE_ROOT "/logi/%.8s_%04d%02d%02d_%02d%02d%02d.csv", prefix,
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    FILE *f = fopen(path, "w");
    if (!f) {
        ESP_LOGW(TAG, "nie mogę utworzyć %s", path);
        return NULL;
    }
    fprintf(f, "%s\n", header);
    if (path_out) {
        strcpy(path_out, path + strlen(SD_STORE_ROOT) + 1);
    }
    return f;
}

sdmmc_card_t *sd_store_take_card(void)
{
    if (s_ready) {
        esp_vfs_fat_sdcard_unmount(SD_STORE_ROOT, s_card);     /* also deinitialises the host */
        s_ready = false;
    }
    static sdmmc_card_t card;
    sdmmc_host_t host = host_config();
    const sdmmc_slot_config_t slot = slot_config();
    if (host.init() != ESP_OK || sdmmc_host_init_slot(host.slot, &slot) != ESP_OK ||
        sdmmc_card_init(&host, &card) != ESP_OK) {
        ESP_LOGE(TAG, "ponowna inicjalizacja karty nieudana");
        return NULL;
    }
    return &card;
}
