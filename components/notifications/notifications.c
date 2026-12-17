#include <stdio.h>
#include <string.h>
#include "notifications.h"
#include "cli.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"

#define MAX_SUBS    4

static const char *TAG = "notif";
static notif_t s_items[NOTIF_MAX];      /* s_items[(s_head - 1 - i) % MAX] = i-th newest */
static int s_head;                      /* next write slot */
static int s_count;
static uint32_t s_next_id = 1;
static SemaphoreHandle_t s_mutex;
static notif_cb_t s_subs[MAX_SUBS];
static int s_sub_cnt;

static notif_t *slot(int index)
{
    return &s_items[(s_head - 1 - index + NOTIF_MAX) % NOTIF_MAX];
}

static void notify(notif_event_t ev, uint32_t id)
{
    for (int i = 0; i < s_sub_cnt; i++) {
        s_subs[i](ev, id);
    }
}

/* strlcpy that never cuts a multi-byte UTF-8 character in half */
static void copy_utf8(char *dst, const char *src, size_t size)
{
    size_t n = strnlen(src, size - 1);
    if (n == size - 1) {
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) {
            n--;                        /* src[n] continues a character: cut before its lead byte */
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Removes the i-th newest entry; caller holds the mutex */
static void remove_at(int i)
{
    /* shift older entries one step towards the newest to close the gap */
    for (int j = i; j < s_count - 1; j++) {
        *slot(j) = *slot(j + 1);
    }
    s_count--;
}

uint32_t notif_add_ext(notif_type_t type, const char *app, const char *title, const char *text, uint32_t ext_id)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; ext_id && i < s_count; i++) {
        if (slot(i)->ext_id == ext_id) {
            remove_at(i);
            break;
        }
    }
    notif_t *n = &s_items[s_head];
    s_head = (s_head + 1) % NOTIF_MAX;
    if (s_count < NOTIF_MAX) {
        s_count++;
    }
    n->id = s_next_id++;
    n->ext_id = ext_id;
    n->type = type;
    n->timestamp = time(NULL);
    n->read = false;
    copy_utf8(n->app, app ? app : "", sizeof(n->app));
    copy_utf8(n->title, title ? title : "", sizeof(n->title));
    copy_utf8(n->text, text ? text : "", sizeof(n->text));
    const uint32_t id = n->id;
    xSemaphoreGive(s_mutex);

    ESP_LOGI(TAG, "#%lu %s: %s", (unsigned long)id, app, title);
    notify(NOTIF_EV_ADDED, id);
    return id;
}

uint32_t notif_add(notif_type_t type, const char *app, const char *title, const char *text)
{
    return notif_add_ext(type, app, title, text, 0);
}

int notif_count(void)
{
    return s_count;
}

int notif_unread(void)
{
    int unread = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_count; i++) {
        unread += !slot(i)->read;
    }
    xSemaphoreGive(s_mutex);
    return unread;
}

bool notif_get(int index, notif_t *out)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool ok = index >= 0 && index < s_count;
    if (ok) {
        *out = *slot(index);
    }
    xSemaphoreGive(s_mutex);
    return ok;
}

void notif_mark_all_read(void)
{
    bool changed = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_count; i++) {
        changed |= !slot(i)->read;
        slot(i)->read = true;
    }
    xSemaphoreGive(s_mutex);
    if (changed) {
        notify(NOTIF_EV_CHANGED, 0);
    }
}

static bool delete_where(bool ext, uint32_t key)
{
    uint32_t id = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; key && i < s_count; i++) {
        if ((ext ? slot(i)->ext_id : slot(i)->id) == key) {
            id = slot(i)->id;
            remove_at(i);
            break;
        }
    }
    xSemaphoreGive(s_mutex);
    if (id) {
        notify(NOTIF_EV_CHANGED, id);
    }
    return id != 0;
}

bool notif_delete(uint32_t id)
{
    return delete_where(false, id);
}

bool notif_delete_ext(uint32_t ext_id)
{
    return delete_where(true, ext_id);
}

void notif_clear(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_count = 0;
    xSemaphoreGive(s_mutex);
    notify(NOTIF_EV_CHANGED, 0);
}

void notif_subscribe(notif_cb_t cb)
{
    if (s_sub_cnt < MAX_SUBS) {
        s_subs[s_sub_cnt++] = cb;
    }
}

/* notif | notif add APP "TITLE" "TEXT" | notif test | notif clear */
static int cmd_notif(int argc, char **argv)
{
    static const struct {
        notif_type_t type;
        const char *app, *title, *text;
    } tests[] = {
        {NOTIF_TYPE_SOCIAL, "WhatsApp", "Jan Kowalski", "Hej, jak tam? Wpadniesz dziś wieczorem na piwo?"},
        {NOTIF_TYPE_CALL, "Telefon", "Mama", "Nieodebrane połączenie"},
        {NOTIF_TYPE_EMAIL, "Gmail", "Praca - spotkanie", "Przypominam o spotkaniu o 15:00 w sali konferencyjnej na drugim piętrze. Proszę przygotować raport z ostatniego kwartału i listę otwartych zadań."},
        {NOTIF_TYPE_SMS, "SMS", "Bank", "Zaksięgowano wpłatę 1234,56 zł. Saldo: 9876,54 zł."},
        {NOTIF_TYPE_CALENDAR, "Kalendarz", "Urodziny Zosi", "Jutro, cały dzień"},
    };
    static int test_idx;

    if (argc >= 2 && strcmp(argv[1], "test") == 0) {
        const int i = test_idx++ % (int)(sizeof(tests) / sizeof(tests[0]));
        notif_add(tests[i].type, tests[i].app, tests[i].title, tests[i].text);
    } else if (argc >= 5 && strcmp(argv[1], "add") == 0) {
        notif_add(NOTIF_TYPE_OTHER, argv[2], argv[3], argv[4]);
    } else if (argc >= 2 && strcmp(argv[1], "clear") == 0) {
        notif_clear();
    } else if (argc != 1) {
        printf("użycie: notif | notif add APP \"TYTUŁ\" \"TREŚĆ\" | notif test | notif clear\n");
        return 1;
    }
    printf("powiadomień: %d, nieprzeczytanych: %d\n", notif_count(), notif_unread());
    notif_t n;
    for (int i = 0; notif_get(i, &n); i++) {
        printf("  %d. #%lu %c %s | %s | %s\n", i, (unsigned long)n.id, n.read ? ' ' : '*', n.app, n.title, n.text);
    }
    return 0;
}

void notif_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    static const esp_console_cmd_t cmd = {
        .command = "notif",
        .help = "Powiadomienia: notif [add APP \"TYTUŁ\" \"TREŚĆ\" | test | clear]",
        .func = cmd_notif,
    };
    cli_register(&cmd);
}
