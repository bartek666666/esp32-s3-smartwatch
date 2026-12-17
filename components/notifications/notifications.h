#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/*
 * Notification store (port of smartwatch_v0.2 notification_bsp, fixed): ring buffer ordered by
 * arrival, not by timestamp - v0.2 always returned the newest entry, and with an invalid clock
 * every entry had the same timestamp. Thread-safe; the BLE task adds entries in stage 4.
 */
#define NOTIF_MAX           10
#define NOTIF_APP_LEN       24
#define NOTIF_TITLE_LEN     48
#define NOTIF_TEXT_LEN      160

typedef enum {
    NOTIF_TYPE_OTHER = 0,
    NOTIF_TYPE_CALL,
    NOTIF_TYPE_SMS,
    NOTIF_TYPE_EMAIL,
    NOTIF_TYPE_SOCIAL,
    NOTIF_TYPE_CALENDAR,
} notif_type_t;

typedef struct {
    uint32_t id;
    uint32_t ext_id;        /* phone-side id (Gadgetbridge), 0 = local */
    notif_type_t type;
    time_t timestamp;
    bool read;
    char app[NOTIF_APP_LEN];
    char title[NOTIF_TITLE_LEN];
    char text[NOTIF_TEXT_LEN];
} notif_t;

typedef enum {
    NOTIF_EV_ADDED,
    NOTIF_EV_CHANGED,       /* read / deleted / cleared */
} notif_event_t;

/* Called in the context of the task that changed the store (not necessarily LVGL!). */
typedef void (*notif_cb_t)(notif_event_t ev, uint32_t id);

void notif_init(void);                  /* also registers the "notif" console command */
uint32_t notif_add(notif_type_t type, const char *app, const char *title, const char *text);
/* Phone notification: an existing entry with the same ext_id is replaced (moves to the top, unread). */
uint32_t notif_add_ext(notif_type_t type, const char *app, const char *title, const char *text, uint32_t ext_id);
int notif_count(void);
int notif_unread(void);
bool notif_get(int index, notif_t *out); /* 0 = newest */
void notif_mark_all_read(void);
bool notif_delete(uint32_t id);
bool notif_delete_ext(uint32_t ext_id);
void notif_clear(void);
void notif_subscribe(notif_cb_t cb);
