#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * Persistent settings: RAM copy is the truth, NVS is written by a worker task (INTERNAL stack)
 * 2 s after the last change - LVGL (PSRAM stack) never touches flash.
 */
typedef struct {
    uint8_t version;
    uint8_t face;               /* 0 = 24 h sun dial, 1 = digital */
    uint8_t brightness;         /* 0..255 */
    uint8_t night;              /* night mode: red palette + low brightness */
    float lat;
    float lon;
    uint32_t color_main;        /* 0xRRGGBB */
    uint32_t color_secondary;
    /* v2 - append only: older blobs are shorter and keep the defaults of new fields */
    uint8_t screen_timeout;     /* seconds without touch before the screen goes dark, 0 = never */
    /* v3 */
    uint8_t boot_long;          /* BOOT long press action (index in the app's action table, 0 = none) */
    uint8_t boot_double;        /* BOOT double press action */
    uint8_t raise_wake;         /* wake the screen when the wrist is raised */
    uint8_t aod;                /* always-on display instead of a dark screen */
    uint16_t step_goal;         /* daily steps */
    /* v4 */
    uint8_t lang;               /* 0 = Polish, 1 = English */
    /* v5 */
    uint8_t airplane;           /* airplane mode: no BLE, no WiFi */
} settings_t;

#define SETTINGS_FACE_SUN24     0
#define SETTINGS_FACE_DIGITAL   1

/* Call once from app_main (initializes NVS). */
esp_err_t settings_init(void);

const settings_t *settings_get(void);

/* Modify settings in place; subscribers are called synchronously in the caller's context.
 * Call from the LVGL context (UI code) - subscribers touch LVGL. */
void settings_update(void (*fn)(settings_t *s, void *ctx), void *ctx);

typedef void (*settings_cb_t)(const settings_t *s);
void settings_subscribe(settings_cb_t cb);
