#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "files.h"
#include "sd_store.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "esp_heap_caps.h"

#define MAX_ENTRIES     100
#define NAME_LEN        64
#define PATH_LEN        192
#define PREVIEW_BYTES   8192
#define ROW_W           340

typedef struct {
    char name[NAME_LEN];
    bool dir;
    uint32_t size;
} entry_t;

static char s_path[PATH_LEN] = SD_STORE_ROOT;
static char s_root[16] = SD_STORE_ROOT;  /* top folder of this browser: /sd or /usb */
static const char *s_title = "PLIKI SD";   /* set by files_open_at() */
static void (*s_on_back)(void);         /* called when the list is left (not for the file view) */
static bool s_to_file;                  /* list closed by opening the file view */
static entry_t *s_entries;              /* PSRAM */
static int s_count;
static lv_obj_t *s_list;
static int s_sel;                       /* entry shown in the file view */
static bool s_replaced;                 /* file view closed by opening another view (none yet) */
static bool s_confirm;                  /* delete pressed once */
static lv_obj_t *s_del_btn;

static void fmt_size(uint32_t b, char *out, size_t n)
{
    if (b < 1024) {
        snprintf(out, n, "%lu B", (unsigned long)b);
    } else if (b < 1024 * 1024) {
        snprintf(out, n, "%lu KB", (unsigned long)(b / 1024));
    } else {
        snprintf(out, n, "%lu.%lu MB", (unsigned long)(b >> 20), (unsigned long)((b % (1 << 20)) * 10 >> 20));
    }
}

static int by_kind_name(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->dir != y->dir) {
        return y->dir - x->dir;         /* folders first */
    }
    return strcasecmp(x->name, y->name);
}

static void read_dir(void)
{
    s_count = 0;
    DIR *d = opendir(s_path);
    if (!d) {
        return;
    }
    struct dirent *de;
    char full[PATH_LEN + 260];
    while ((de = readdir(d)) && s_count < MAX_ENTRIES) {
        entry_t *e = &s_entries[s_count];
        strlcpy(e->name, de->d_name, sizeof(e->name));
        e->dir = de->d_type == DT_DIR;
        e->size = 0;
        if (!e->dir) {
            struct stat st;
            snprintf(full, sizeof(full), "%s/%s", s_path, de->d_name);
            if (stat(full, &st) == 0) {
                e->size = (uint32_t)st.st_size;
            }
        }
        s_count++;
    }
    closedir(d);
    qsort(s_entries, s_count, sizeof(entry_t), by_kind_name);
}

static bool at_root(void)
{
    return strcmp(s_path, s_root) == 0;
}

static void build_list(void);
static void open_file(void *arg);

static void row_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0) {                                  /* ".." */
        char *slash = strrchr(s_path, '/');
        if (slash && !at_root()) {
            *slash = '\0';
        }
        build_list();
        return;
    }
    if (s_entries[idx].dir && lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
        const size_t len = strlen(s_path);
        snprintf(s_path + len, sizeof(s_path) - len, "/%s", s_entries[idx].name);
        lv_async_call((lv_async_cb_t)build_list, NULL);    /* we are inside a row's event */
        return;
    }
    s_sel = idx;
    lv_async_call(open_file, (void *)(intptr_t)idx);
}

static void add_row(const char *name, const char *right, bool dir, int idx)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 34);
    lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
    lv_obj_set_scrollable(row, false);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)idx);
    if (idx >= 0) {
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)idx);
    }
    lv_obj_t *n = ui_theme_label(row, &font_hud_18, dir ? ui_pal.main : ui_pal.secondary, "");
    lv_label_set_text_fmt(n, "%s%s", dir ? LV_SYMBOL_DIRECTORY " " : "", name);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(n, ROW_W - 90);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *r = ui_theme_label(row, &font_hud_18, ui_pal.secondary, right);
    lv_obj_set_style_text_opa(r, 170, 0);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void build_list(void)
{
    if (!s_list) {
        return;
    }
    read_dir();
    lv_obj_clean(s_list);
    if (!at_root()) {
        add_row("..", "", true, -1);
    }
    for (int i = 0; i < s_count; i++) {
        char sz[16] = "";
        if (!s_entries[i].dir) {
            fmt_size(s_entries[i].size, sz, sizeof(sz));
        }
        add_row(s_entries[i].name, sz, s_entries[i].dir, i);
    }
    uint64_t total, free_b;
    char status[PATH_LEN + 32];
    const char *rel = s_path + strlen(s_root);
    if (strcmp(s_root, SD_STORE_ROOT) == 0 && sd_store_space(&total, &free_b)) {
        snprintf(status, sizeof(status), TR("%s  ::  WOLNE %llu MB", "%s  ::  FREE %llu MB"), rel[0] ? rel : "/", (unsigned long long)(free_b >> 20));
    } else {
        snprintf(status, sizeof(status), "%s", rel[0] ? rel : "/");
    }
    tool_view_set_status(status);
}

static void list_on_close(void)
{
    s_list = NULL;
    if (s_to_file) {
        s_to_file = false;
    } else if (s_on_back) {
        s_on_back();
    }
}

static void open_list(void)
{
    s_list = tool_view_open(s_title, list_on_close);
    build_list();
}

/* ---------- file view: preview + delete ---------- */

static bool is_text(const char *name)
{
    static const char *const EXT[] = {".txt", ".csv", ".log", ".json", ".md", ".ini", ".cfg"};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof(EXT) / sizeof(EXT[0]); i++) {
        if (strcasecmp(dot, EXT[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void file_on_close(void)
{
    s_del_btn = NULL;
    if (!s_replaced) {
        open_list();                    /* back to the folder */
    }
    s_replaced = false;
}

static void act_delete(void)
{
    if (!s_confirm) {
        s_confirm = true;
        lv_label_set_text(lv_obj_get_child(s_del_btn, 0), TR("NA PEWNO?", "SURE?"));
        return;
    }
    char full[PATH_LEN + NAME_LEN];
    snprintf(full, sizeof(full), "%s/%s", s_path, s_entries[s_sel].name);
    const bool ok = s_entries[s_sel].dir ? rmdir(full) == 0 : unlink(full) == 0;
    if (ok) {
        tool_view_close();              /* back to the list */
    } else {
        tool_view_toast(s_entries[s_sel].dir ? TR("FOLDER NIEPUSTY", "FOLDER NOT EMPTY") : TR("BŁĄD USUWANIA", "DELETE FAILED"), TOOL_TOAST_ERR);
        s_confirm = false;
        lv_label_set_text(lv_obj_get_child(s_del_btn, 0), TR("USUŃ", "DELETE"));
    }
}

static void open_file(void *arg)
{
    const int idx = (int)(intptr_t)arg;
    const entry_t *e = &s_entries[idx];
    s_to_file = true;
    lv_obj_t *c = tool_view_open_custom(e->name, file_on_close);
    s_confirm = false;
    char sz[16];
    fmt_size(e->size, sz, sizeof(sz));
    tool_view_set_status(e->dir ? TR("FOLDER", "FOLDER") : sz);

    if (!e->dir && is_text(e->name)) {
        lv_obj_set_scrollable(c, true);
        lv_obj_set_scroll_dir(c, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_hor(c, 34, 0);
        char *buf = heap_caps_malloc(PREVIEW_BYTES + 16, MALLOC_CAP_SPIRAM);
        char full[PATH_LEN + NAME_LEN];
        snprintf(full, sizeof(full), "%s/%s", s_path, e->name);
        FILE *f = fopen(full, "r");
        size_t n = f ? fread(buf, 1, PREVIEW_BYTES, f) : 0;
        if (f) {
            fclose(f);
        }
        while (n > 0 && ((unsigned char)buf[n - 1] & 0xC0) == 0x80) {
            n--;                        /* don't end in the middle of a UTF-8 character */
        }
        if (n > 0 && (unsigned char)buf[n - 1] >= 0xC0) {
            n--;
        }
        for (size_t i = 0; i < n; i++) {
            if ((unsigned char)buf[i] < 0x20 && buf[i] != '\n') {
                buf[i] = ' ';
            }
        }
        strcpy(buf + n, e->size > PREVIEW_BYTES ? "\n[...]" : "");
        lv_obj_t *l = ui_theme_label(c, &font_hud_18, ui_pal.secondary, buf);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        free(buf);
    } else {
        lv_obj_t *l = ui_theme_label(c, &font_hud_24, ui_pal.secondary, e->dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE);
        lv_obj_center(l);
    }
    s_del_btn = tool_view_add_action(TR("USUŃ", "DELETE"), act_delete);
}

void files_open_at(const char *root, const char *title, void (*on_back)(void))
{
    if (!s_entries) {
        s_entries = heap_caps_calloc(MAX_ENTRIES, sizeof(entry_t), MALLOC_CAP_SPIRAM);
    }
    if (strcmp(root, s_root) != 0) {
        strlcpy(s_root, root, sizeof(s_root));
        strlcpy(s_path, root, sizeof(s_path));
    }
    s_title = title;
    s_on_back = on_back;
    s_to_file = false;
    open_list();
}

void files_open(void)
{
    if (!sd_store_ready()) {
        tool_view_open(TR("PLIKI SD", "SD FILES"), NULL);
        tool_view_toast(TR("BRAK KARTY SD", "NO SD CARD"), TOOL_TOAST_ERR);
        return;
    }
    files_open_at(SD_STORE_ROOT, TR("PLIKI SD", "SD FILES"), NULL);
}
