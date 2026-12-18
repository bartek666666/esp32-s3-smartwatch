#include "ui_theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "gadgetbridge.h"
#include "steps.h"
#include "gb_parse.h"
#include "ble_link.h"
#include "notifications.h"
#include "music_remote.h"
#include "time_service.h"
#include "board_battery.h"
#include "cli.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define DEVICE_NAME     "Bangle.js 2012"    /* GB accepts "Bangle\.js.*" (BangleJSCoordinator) */
#define QUEUE_LEN       16
#define CALL_EXT_ID     0xFFFFFFF0u         /* ext_id of the "incoming call" notification */
#define STATUS_PERIOD_MS (10 * 60 * 1000)   /* battery report to the phone */
#define USB_MV          4350                /* above: no battery, USB voltage (see face_digital) */

static const char *TAG = "gb";

typedef enum {
    EV_LINE,
    EV_CONNECTED,
    EV_DISCONNECTED,
    EV_MUSIC,
    EV_FIND_PHONE,
} ev_kind_t;

typedef struct {
    ev_kind_t kind;
    char *line;                         /* EV_LINE: heap copy, freed by the task */
    size_t len;
    music_cmd_t cmd;                    /* EV_MUSIC */
    bool on;                            /* EV_FIND_PHONE */
} ev_t;

static QueueHandle_t s_queue;
static gb_msg_t *s_msg;                 /* PSRAM, used only by the gb task */
static volatile bool s_connected;
static volatile int64_t s_last_sync;
static uint32_t s_rx_lines;

/* ---------- watch -> phone ---------- */

static bool send_json(const char *json)
{
    char line[160];
    const int n = snprintf(line, sizeof(line), "%s\r\n", json);    /* GB drops the char before '\n' */
    if (ble_link_send(line, n) != ESP_OK) {
        ESP_LOGW(TAG, "wysyłka nieudana: %s", json);
        return false;
    }
    return true;
}

/* Steps since the last report as one activity sample (Bangle.js "act"); kept for later on failure */
static void send_steps(void)
{
    const uint32_t n = steps_take_unsent();
    if (!n) {
        return;
    }
    char json[48];
    snprintf(json, sizeof(json), "{\"t\":\"act\",\"stp\":%lu}", (unsigned long)n);
    if (!send_json(json)) {
        steps_give_back(n);
    }
}

static void send_status(void)
{
    const uint32_t mv = board_battery_mv();
    char json[80];
    snprintf(json, sizeof(json), "{\"t\":\"status\",\"bat\":%u,\"volt\":%lu.%02lu,\"chg\":%d}",
             board_battery_percent(mv), (unsigned long)(mv / 1000), (unsigned long)(mv % 1000 / 10), mv > USB_MV);
    send_json(json);
}

/* Music buttons -> phone; PLAY_PAUSE becomes play/pause from the known state */
static void send_music(music_cmd_t cmd)
{
    static const char *const NAMES[] = {
        [MUSIC_CMD_PREV] = "previous", [MUSIC_CMD_PLAY_PAUSE] = "playpause", [MUSIC_CMD_NEXT] = "next",
        [MUSIC_CMD_VOL_DOWN] = "volumedown", [MUSIC_CMD_VOL_UP] = "volumeup",
    };
    const char *n = NAMES[cmd];
    if (cmd == MUSIC_CMD_PLAY_PAUSE) {
        music_state_t st;
        music_remote_get(&st);
        n = st.playing ? "pause" : "play";
    }
    char json[48];
    snprintf(json, sizeof(json), "{\"t\":\"music\",\"n\":\"%s\"}", n);
    send_json(json);
}

/* ---------- phone -> watch ---------- */

static notif_type_t type_for(const char *src)
{
    static const struct {
        const char *needle;
        notif_type_t type;
    } map[] = {
        {"sms", NOTIF_TYPE_SMS}, {"messages", NOTIF_TYPE_SMS}, {"wiadomo", NOTIF_TYPE_SMS},
        {"mail", NOTIF_TYPE_EMAIL}, {"outlook", NOTIF_TYPE_EMAIL},
        {"messenger", NOTIF_TYPE_SOCIAL}, {"whatsapp", NOTIF_TYPE_SOCIAL}, {"signal", NOTIF_TYPE_SOCIAL},
        {"telegram", NOTIF_TYPE_SOCIAL}, {"discord", NOTIF_TYPE_SOCIAL}, {"instagram", NOTIF_TYPE_SOCIAL},
        {"facebook", NOTIF_TYPE_SOCIAL},
        {"calendar", NOTIF_TYPE_CALENDAR}, {"kalendarz", NOTIF_TYPE_CALENDAR},
        {"phone", NOTIF_TYPE_CALL}, {"telefon", NOTIF_TYPE_CALL},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcasestr(src, map[i].needle)) {
            return map[i].type;
        }
    }
    return NOTIF_TYPE_OTHER;
}

static const char *first_nonempty(const char *a, const char *b, const char *c)
{
    return *a ? a : *b ? b : c;
}

static void on_notify(const gb_msg_t *m)
{
    const char *src = gb_get_str(m, "src", "");
    const char *title = gb_get_str(m, "title", "");
    const char *sender = gb_get_str(m, "sender", "");
    const char *subject = gb_get_str(m, "subject", "");
    const char *body = gb_get_str(m, "body", "");
    const uint32_t ext = (uint32_t)gb_get_int(m, "id", 0);
    notif_add_ext(type_for(src), *src ? src : "Telefon", first_nonempty(title, sender, subject),
                  *body ? body : subject, ext);
}

static void on_call(const gb_msg_t *m)
{
    const char *cmd = gb_get_str(m, "cmd", "");
    if (strcmp(cmd, "incoming") == 0) {
        const char *name = gb_get_str(m, "name", "");
        const char *number = gb_get_str(m, "number", "");
        notif_add_ext(NOTIF_TYPE_CALL, "Telefon", first_nonempty(name, number, "Nieznany"),
                      TR("Połączenie przychodzące", "Incoming call"), CALL_EXT_ID);
    } else {
        notif_delete_ext(CALL_EXT_ID);          /* accept / start / end / reject */
    }
}

static void on_musicinfo(const gb_msg_t *m)
{
    const long dur = gb_get_int(m, "dur", 0);          /* -1 = unknown (e.g. YouTube) */
    music_remote_set_track("", gb_get_str(m, "track", ""), gb_get_str(m, "artist", ""), dur > 0 ? (uint32_t)dur : 0);
}

static void on_musicstate(const gb_msg_t *m)
{
    const long pos = gb_get_int(m, "position", 0);
    music_remote_set_playing(strcmp(gb_get_str(m, "state", ""), "play") == 0, pos > 0 ? (uint32_t)pos : 0);
}

static void handle_line(const char *line, size_t len)
{
    s_rx_lines++;
    switch (gb_parse_line(line, len, s_msg)) {
    case GB_LINE_SETTIME:
        if (s_msg->time > 1700000000) {         /* sanity: after 2023 */
            time_service_set_utc((time_t)s_msg->time);
            s_last_sync = s_msg->time;
            ESP_LOGI(TAG, "czas z telefonu: %lld", (long long)s_msg->time);
        }
        break;

    case GB_LINE_MSG: {
        const char *t = gb_get(s_msg, "t");
        if (strcmp(t, "notify") == 0) {
            on_notify(s_msg);
        } else if (strcmp(t, "notify-") == 0) {
            notif_delete_ext((uint32_t)gb_get_int(s_msg, "id", 0));
        } else if (strcmp(t, "call") == 0) {
            on_call(s_msg);
        } else if (strcmp(t, "musicinfo") == 0) {
            on_musicinfo(s_msg);
        } else if (strcmp(t, "musicstate") == 0) {
            on_musicstate(s_msg);
        } else if (strcmp(t, "audio") == 0) {
            music_remote_set_volume((uint8_t)gb_get_int(s_msg, "v", 50));
        } else {
            ESP_LOGI(TAG, "pominięte: %s", t);
        }
        break;
    }

    case GB_LINE_NONE:
        ESP_LOGD(TAG, "nieznana linia (%u B)", (unsigned)len);
        break;
    }
}

static void gb_task(void *arg)
{
    ev_t ev;
    for (;;) {
        if (xQueueReceive(s_queue, &ev, pdMS_TO_TICKS(STATUS_PERIOD_MS)) != pdTRUE) {
            if (s_connected) {
                send_status();
                send_steps();
            }
            continue;
        }
        switch (ev.kind) {
        case EV_LINE:
            handle_line(ev.line, ev.len);
            free(ev.line);
            break;
        case EV_CONNECTED:
            s_connected = true;
            music_remote_set_connected(true);
            send_json("{\"t\":\"ver\",\"fw\":\"0.3\",\"hw\":\"2.012\"}");
            send_status();
            send_steps();
            break;
        case EV_DISCONNECTED:
            s_connected = false;
            music_remote_set_connected(false);
            break;
        case EV_MUSIC:
            send_music(ev.cmd);
            break;
        case EV_FIND_PHONE:
            send_json(ev.on ? "{\"t\":\"findPhone\",\"n\":true}" : "{\"t\":\"findPhone\",\"n\":false}");
            break;
        }
    }
}

/* ---------- ble_link callbacks (NimBLE host task: copy and queue, never block) ---------- */

static void post_line(const char *line, size_t len)
{
    ev_t ev = {.kind = EV_LINE, .len = len, .line = heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM)};
    if (!ev.line) {
        return;
    }
    memcpy(ev.line, line, len + 1);
    if (xQueueSend(s_queue, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "kolejka pełna, linia pominięta");
        free(ev.line);
    }
}

static void on_conn(bool connected)
{
    const ev_t ev = {.kind = connected ? EV_CONNECTED : EV_DISCONNECTED};
    xQueueSend(s_queue, &ev, 0);
}

/* music_remote backend (LVGL task): queue it, BLE sending may wait for buffers */
static void music_backend(music_cmd_t cmd)
{
    const ev_t ev = {.kind = EV_MUSIC, .cmd = cmd};
    xQueueSend(s_queue, &ev, 0);
}

void gadgetbridge_find_phone(bool ring)
{
    const ev_t ev = {.kind = EV_FIND_PHONE, .on = ring};
    xQueueSend(s_queue, &ev, 0);
}

/* gb | gb <line>   e.g. gb GB({t:'notify',id:5,src:'Test',title:'Hej',body:'abc'}) */
static int cmd_gb(int argc, char **argv)
{
    if (argc >= 2) {
        char line[512] = "";
        for (int i = 1; i < argc; i++) {        /* the console split the line on spaces - join it back */
            if (i > 1) {
                strlcat(line, " ", sizeof(line));
            }
            strlcat(line, argv[i], sizeof(line));
        }
        post_line(line, strlen(line));
        return 0;
    }
    printf("BLE: %s, linii odebranych: %lu, ostatni czas z telefonu: %lld\n",
           ble_link_is_connected() ? "połączony" : "reklama", (unsigned long)s_rx_lines, (long long)s_last_sync);
    return 0;
}

void gadgetbridge_init(void)
{
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(ev_t));
    s_msg = heap_caps_malloc(sizeof(gb_msg_t), MALLOC_CAP_SPIRAM);
    xTaskCreate(gb_task, "gb", 4096, NULL, 4, NULL);
    ble_link_subscribe(on_conn);
    music_remote_set_backend(music_backend);
    if (ble_link_init(DEVICE_NAME, post_line) != ESP_OK) {
        ESP_LOGE(TAG, "BLE nie wystartował");
    }
    static const esp_console_cmd_t cmd = {
        .command = "gb",
        .help = "Gadgetbridge: gb | gb <linia> (np. gb GB({t:'notify',id:5,src:'Test',title:'Hej',body:'abc'}))",
        .func = cmd_gb,
    };
    cli_register(&cmd);
}

bool gadgetbridge_connected(void)
{
    return s_connected;
}

int64_t gadgetbridge_last_time_sync(void)
{
    return s_last_sync;
}
