#include "settings_store.h"
#include <stddef.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

#define SETTINGS_VERSION    5
#define SETTINGS_V1_SIZE    offsetof(settings_t, screen_timeout)
#define NVS_NS              "watch"
#define NVS_KEY             "cfg"
#define SAVE_DELAY_MS       2000
#define MAX_SUBSCRIBERS     8

static const char *TAG = "settings";
static settings_t s_cfg;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_worker;
static settings_cb_t s_subs[MAX_SUBSCRIBERS];
static int s_sub_cnt;

static void set_defaults(settings_t *s)
{
    *s = (settings_t){
        .version = SETTINGS_VERSION,
        .face = SETTINGS_FACE_SUN24,
        .brightness = 200,
        .night = 0,
        .lat = 52.23f,          /* Warszawa */
        .lon = 21.01f,
        .color_main = 0xFF4D4D,
        .color_secondary = 0x5CF2E6,
        .screen_timeout = 30,
        .boot_long = 1,         /* flashlight (main.c action table) */
        .boot_double = 0,
        .raise_wake = 1,
        .aod = 0,
        .step_goal = 8000,
        .lang = 0,
        .airplane = 0,
    };
}

static void save_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* debounce: wait until no change for SAVE_DELAY_MS */
        while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(SAVE_DELAY_MS)) > 0) {
        }
        settings_t copy;
        taskENTER_CRITICAL(&s_lock);
        copy = s_cfg;
        taskEXIT_CRITICAL(&s_lock);

        nvs_handle_t h;
        esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
        if (err == ESP_OK) {
            err = nvs_set_blob(h, NVS_KEY, &copy, sizeof(copy));
            if (err == ESP_OK) {
                err = nvs_commit(h);
            }
            nvs_close(h);
        }
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Zapisano do NVS");
        } else {
            ESP_LOGE(TAG, "Zapis NVS nieudany: %s", esp_err_to_name(err));
        }
    }
}

esp_err_t settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS do wyczyszczenia (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(err));
        set_defaults(&s_cfg);
        return err;
    }

    set_defaults(&s_cfg);
    bool migrated = false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        /* pre-filled with defaults: a shorter blob from an older version leaves new fields at default */
        settings_t loaded = s_cfg;
        size_t len = sizeof(loaded);
        if (nvs_get_blob(h, NVS_KEY, &loaded, &len) == ESP_OK && len >= SETTINGS_V1_SIZE && len <= sizeof(loaded) &&
            loaded.version >= 1 && loaded.version <= SETTINGS_VERSION) {
            if (loaded.version < 3) {
                /* a v2 blob ends with padding over the first v3 bytes: take the v3 defaults */
                loaded.boot_long = s_cfg.boot_long;
                loaded.boot_double = s_cfg.boot_double;
                loaded.raise_wake = s_cfg.raise_wake;
                loaded.aod = s_cfg.aod;
                loaded.step_goal = s_cfg.step_goal;
            }
            if (loaded.version < 5) {
                loaded.airplane = s_cfg.airplane;
            }
            if (loaded.version < 4) {
                loaded.lang = s_cfg.lang;       /* v3 blob padding covers the v4 byte */
            }
            if (loaded.version != SETTINGS_VERSION) {
                ESP_LOGI(TAG, "Migracja ustawień v%u -> v%u", loaded.version, SETTINGS_VERSION);
                loaded.version = SETTINGS_VERSION;
                migrated = true;
            }
            s_cfg = loaded;
            ESP_LOGI(TAG, "Wczytano: tarcza %u, jasność %u, noc %u, %.2f/%.2f", s_cfg.face, s_cfg.brightness,
                     s_cfg.night, s_cfg.lat, s_cfg.lon);
        } else {
            ESP_LOGI(TAG, "Brak zapisanych ustawień - domyślne");
        }
        nvs_close(h);
    }
    xTaskCreate(save_task, "settings_save", 4096, NULL, 1, &s_worker);
    if (migrated) {
        xTaskNotifyGive(s_worker);      /* store in the new format, otherwise every boot migrates again */
    }
    return ESP_OK;
}

const settings_t *settings_get(void)
{
    return &s_cfg;
}

void settings_update(void (*fn)(settings_t *s, void *ctx), void *ctx)
{
    taskENTER_CRITICAL(&s_lock);
    settings_t tmp = s_cfg;
    taskEXIT_CRITICAL(&s_lock);
    fn(&tmp, ctx);
    taskENTER_CRITICAL(&s_lock);
    s_cfg = tmp;
    taskEXIT_CRITICAL(&s_lock);

    if (s_worker) {
        xTaskNotifyGive(s_worker);
    }
    for (int i = 0; i < s_sub_cnt; i++) {
        s_subs[i](&s_cfg);
    }
}

void settings_subscribe(settings_cb_t cb)
{
    if (s_sub_cnt < MAX_SUBSCRIBERS) {
        s_subs[s_sub_cnt++] = cb;
    }
}
