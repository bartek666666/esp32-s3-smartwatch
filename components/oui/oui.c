#include "ui_theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "oui.h"
#include "sd_store.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define OUI_PATH    SD_STORE_ROOT "/oui.txt"
#define LINE        48          /* "AABBCC " + 40 name + '\n' (tools/gen_oui.py) */
#define NAME_LEN    40
#define CACHE       16

static SemaphoreHandle_t s_mutex;
static int s_present = -1;      /* -1 = not checked yet */
static long s_lines;
static struct {
    uint32_t oui;
    char name[NAME_LEN + 1];
} s_cache[CACHE];
static int s_cache_next;

static bool open_db(FILE **f)
{
    if (s_present == 0 || !sd_store_ready()) {
        return false;
    }
    *f = fopen(OUI_PATH, "r");
    if (!*f) {
        s_present = 0;
        return false;
    }
    if (s_present < 0) {
        fseek(*f, 0, SEEK_END);
        s_lines = ftell(*f) / LINE;
        s_present = s_lines > 0;
    }
    return s_present == 1;
}

static bool search(FILE *f, uint32_t oui, char *name)
{
    long lo = 0, hi = s_lines - 1;
    char line[LINE + 1];
    while (lo <= hi) {
        const long mid = (lo + hi) / 2;
        if (fseek(f, mid * LINE, SEEK_SET) != 0 || fread(line, 1, LINE, f) != LINE) {
            return false;
        }
        line[6] = '\0';
        const uint32_t key = (uint32_t)strtoul(line, NULL, 16);
        if (key == oui) {
            int n = NAME_LEN;
            while (n > 0 && (line[7 + n - 1] == ' ' || line[7 + n - 1] == '\n')) {
                n--;                    /* trim the padding */
            }
            memcpy(name, line + 7, n);
            name[n] = '\0';
            return true;
        }
        if (key < oui) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return false;
}

const char *oui_lookup(const uint8_t mac[6], char *out, size_t size)
{
    out[0] = '\0';
    if (mac[0] & 0x02) {
        strlcpy(out, TR("LOSOWY", "RANDOM"), size);
        return out;
    }
    const uint32_t oui = (uint32_t)mac[0] << 16 | mac[1] << 8 | mac[2];
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();      /* first call happens from one task in practice */
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < CACHE; i++) {
        if (s_cache[i].oui == oui && s_cache[i].name[0]) {
            strlcpy(out, s_cache[i].name, size);
            xSemaphoreGive(s_mutex);
            return out;
        }
    }
    FILE *f;
    char name[NAME_LEN + 1];
    if (open_db(&f)) {
        if (search(f, oui, name)) {
            strlcpy(out, name, size);
            s_cache[s_cache_next].oui = oui;
            strcpy(s_cache[s_cache_next].name, name);
            s_cache_next = (s_cache_next + 1) % CACHE;
        }
        fclose(f);
    }
    xSemaphoreGive(s_mutex);
    return out;
}

bool oui_available(void)
{
    FILE *f;
    if (s_present < 0 && open_db(&f)) {
        fclose(f);
    }
    return s_present == 1;
}
