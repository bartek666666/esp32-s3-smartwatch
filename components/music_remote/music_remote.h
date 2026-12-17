#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Remote control of the phone's media player (user decision 2026-12-16: no playback on the watch,
 * the S3 has no Bluetooth Classic). The state comes from the phone - BLE in stage 4, console now;
 * commands go to a backend. Without a backend the module simulates a player (UI testing).
 */
typedef enum {
    MUSIC_CMD_PREV,
    MUSIC_CMD_PLAY_PAUSE,
    MUSIC_CMD_NEXT,
    MUSIC_CMD_VOL_DOWN,
    MUSIC_CMD_VOL_UP,
} music_cmd_t;

typedef struct {
    bool connected;
    bool playing;
    char app[24];
    char title[64];
    char artist[48];
    uint32_t duration_s;    /* 0 = unknown */
    uint32_t position_s;    /* extrapolated while playing */
    uint8_t volume;         /* 0..100 */
} music_state_t;

void music_remote_init(void);       /* also registers the "music" console command */
void music_remote_get(music_state_t *out);

/* Phone side (BLE task in stage 4; thread-safe). */
void music_remote_set_connected(bool connected);
void music_remote_set_track(const char *app, const char *title, const char *artist, uint32_t duration_s);
void music_remote_set_playing(bool playing, uint32_t position_s);
void music_remote_set_volume(uint8_t volume);

/* Watch side: button pressed. */
void music_remote_command(music_cmd_t cmd);

typedef void (*music_backend_t)(music_cmd_t cmd);
void music_remote_set_backend(music_backend_t backend);

/* Called in the context of the task that changed the state (not necessarily LVGL!). */
typedef void (*music_cb_t)(void);
void music_remote_subscribe(music_cb_t cb);
