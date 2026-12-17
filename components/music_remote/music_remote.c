#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "music_remote.h"
#include "cli.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_rom_crc.h"

#define MAX_SUBS    2
#define VOL_STEP    10

static const char *TAG = "music";
static music_state_t s_state;
static int64_t s_position_at_us;        /* when position_s was reported */
static SemaphoreHandle_t s_mutex;
static music_backend_t s_backend;
static music_cb_t s_subs[MAX_SUBS];
static int s_sub_cnt;

/*
 * Last track survives a reset in RTC memory: Gadgetbridge sends track info only when it changes
 * and never on reconnect, so after a reboot the watch would show nothing until the next track.
 */
#define KEEP_MAGIC  0x4D555331u
typedef struct {
    uint32_t magic;
    char title[sizeof(((music_state_t *)0)->title)];
    char artist[sizeof(((music_state_t *)0)->artist)];
    uint32_t duration_s;
    uint32_t crc;
} keep_t;
static RTC_NOINIT_ATTR keep_t s_keep;

static uint32_t keep_crc(void)
{
    return esp_rom_crc32_le(0, (const uint8_t *)&s_keep, offsetof(keep_t, crc));
}

static void keep_save(void)     /* caller holds the mutex */
{
    s_keep.magic = KEEP_MAGIC;
    memcpy(s_keep.title, s_state.title, sizeof(s_keep.title));
    memcpy(s_keep.artist, s_state.artist, sizeof(s_keep.artist));
    s_keep.duration_s = s_state.duration_s;
    s_keep.crc = keep_crc();
}

static void keep_restore(void)
{
    if (s_keep.magic != KEEP_MAGIC || s_keep.crc != keep_crc()) {
        return;
    }
    s_keep.title[sizeof(s_keep.title) - 1] = '\0';
    s_keep.artist[sizeof(s_keep.artist) - 1] = '\0';
    strcpy(s_state.title, s_keep.title);
    strcpy(s_state.artist, s_keep.artist);
    s_state.duration_s = s_keep.duration_s;
}

static void notify(void)
{
    for (int i = 0; i < s_sub_cnt; i++) {
        s_subs[i]();
    }
}

static void copy_utf8(char *dst, const char *src, size_t size)
{
    size_t n = strnlen(src, size - 1);
    if (n == size - 1) {
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) {
            n--;
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static uint32_t position_now(void)
{
    uint32_t pos = s_state.position_s;
    if (s_state.playing) {
        pos += (uint32_t)((esp_timer_get_time() - s_position_at_us) / 1000000);
    }
    return s_state.duration_s ? (pos < s_state.duration_s ? pos : s_state.duration_s) : pos;
}

void music_remote_get(music_state_t *out)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_state;
    out->position_s = position_now();
    xSemaphoreGive(s_mutex);
}

void music_remote_set_connected(bool connected)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.connected = connected;
    if (!connected) {
        s_state.playing = false;
    }
    xSemaphoreGive(s_mutex);
    notify();
}

void music_remote_set_track(const char *app, const char *title, const char *artist, uint32_t duration_s)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char t[sizeof(s_state.title)];
    copy_utf8(t, title ? title : "", sizeof(t));
    if (strcmp(t, s_state.title) != 0) {
        /* new track: position from 0 (the phone resends info for the same track, e.g. once dur is known) */
        s_state.position_s = 0;
        s_position_at_us = esp_timer_get_time();
    }
    copy_utf8(s_state.app, app ? app : "", sizeof(s_state.app));
    strcpy(s_state.title, t);
    copy_utf8(s_state.artist, artist ? artist : "", sizeof(s_state.artist));
    s_state.duration_s = duration_s;
    keep_save();
    xSemaphoreGive(s_mutex);
    notify();
}

void music_remote_set_playing(bool playing, uint32_t position_s)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.playing = playing;
    s_state.position_s = position_s;
    s_position_at_us = esp_timer_get_time();
    xSemaphoreGive(s_mutex);
    notify();
}

void music_remote_set_volume(uint8_t volume)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state.volume = volume > 100 ? 100 : volume;
    xSemaphoreGive(s_mutex);
    notify();
}

/* No phone yet: behave like a player so the screen can be tested */
static void simulate(music_cmd_t cmd)
{
    music_state_t st;
    music_remote_get(&st);
    static int track = 1;
    char title[24];
    switch (cmd) {
    case MUSIC_CMD_PLAY_PAUSE:
        music_remote_set_playing(!st.playing, st.position_s);
        break;
    case MUSIC_CMD_NEXT:
    case MUSIC_CMD_PREV:
        track += cmd == MUSIC_CMD_NEXT ? 1 : -1;
        snprintf(title, sizeof(title), "Utwór testowy %d", track);
        music_remote_set_track("SYMULACJA", title, "Wykonawca", 180 + track * 7 % 60);
        music_remote_set_playing(st.playing, 0);
        break;
    case MUSIC_CMD_VOL_UP:
        music_remote_set_volume(st.volume + VOL_STEP > 100 ? 100 : st.volume + VOL_STEP);
        break;
    case MUSIC_CMD_VOL_DOWN:
        music_remote_set_volume(st.volume < VOL_STEP ? 0 : st.volume - VOL_STEP);
        break;
    }
}

void music_remote_command(music_cmd_t cmd)
{
    static const char *const NAMES[] = {"PREV", "PLAY/PAUSE", "NEXT", "VOL-", "VOL+"};
    ESP_LOGI(TAG, "Komenda %s%s", NAMES[cmd], s_backend ? "" : " (symulacja)");
    if (s_backend) {
        s_backend(cmd);
    } else if (s_state.connected) {
        simulate(cmd);
    }
}

void music_remote_set_backend(music_backend_t backend)
{
    s_backend = backend;
}

void music_remote_subscribe(music_cb_t cb)
{
    if (s_sub_cnt < MAX_SUBS) {
        s_subs[s_sub_cnt++] = cb;
    }
}

/* music | music set "TITLE" "ARTIST" SECONDS [APP] | music play | music pause | music on | music off */
static int cmd_music(int argc, char **argv)
{
    if (argc >= 5 && strcmp(argv[1], "set") == 0) {
        music_remote_set_connected(true);
        music_remote_set_track(argc >= 6 ? argv[5] : "KONSOLA", argv[2], argv[3], (uint32_t)atoi(argv[4]));
    } else if (argc == 2 && strcmp(argv[1], "play") == 0) {
        music_remote_set_playing(true, s_state.position_s);
    } else if (argc == 2 && strcmp(argv[1], "pause") == 0) {
        music_state_t st;
        music_remote_get(&st);
        music_remote_set_playing(false, st.position_s);
    } else if (argc == 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)) {
        music_remote_set_connected(argv[1][1] == 'n');
    } else if (argc != 1) {
        printf("użycie: music | music set \"TYTUŁ\" \"WYKONAWCA\" SEKUNDY [APLIKACJA] | play | pause | on | off\n");
        return 1;
    }
    music_state_t st;
    music_remote_get(&st);
    printf("%s, %s: %s - %s [%s] %lu/%lu s, głośność %u%%\n", st.connected ? "połączony" : "rozłączony",
           st.playing ? "gra" : "pauza", st.artist, st.title, st.app, (unsigned long)st.position_s,
           (unsigned long)st.duration_s, st.volume);
    return 0;
}

void music_remote_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    s_state.volume = 50;
    keep_restore();
    static const esp_console_cmd_t cmd = {
        .command = "music",
        .help = "Pilot muzyki: music [set \"TYTUŁ\" \"WYKONAWCA\" SEK [APP] | play | pause | on | off]",
        .func = cmd_music,
    };
    cli_register(&cmd);
}
