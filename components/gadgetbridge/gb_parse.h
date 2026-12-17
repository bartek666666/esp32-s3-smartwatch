#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Parser of lines sent by Gadgetbridge to a "Bangle.js" (plain C, no IDF - tested on the PC with
 * tools/test_gb_parse.c). GB writes Espruino code, not strict JSON:
 *   \x10setTime(1766000000);E.setTimeZone(1.0);...       -> GB_LINE_SETTIME
 *   \x10GB({"t":"notify","id":5,"title":"Hej",...})      -> GB_LINE_MSG (flat fields only)
 * Strings are ISO-8859-1 with JS escapes: \uHHHH (ą ę ł...), \xHH (ó...), raw bytes 128-255,
 * octal \N, or the whole value as atob("base64"). Everything is decoded to UTF-8; characters
 * outside the BMP (emoji) become '?'. Nested objects / arrays are skipped.
 */
#define GB_MAX_FIELDS   16
#define GB_KEY_LEN      16
#define GB_BUF_LEN      1536

typedef enum {
    GB_LINE_NONE,       /* empty / unknown / malformed */
    GB_LINE_SETTIME,
    GB_LINE_MSG,
} gb_line_kind_t;

typedef struct {
    int64_t time;                       /* GB_LINE_SETTIME: unix seconds (UTC) */
    int count;
    struct {
        char key[GB_KEY_LEN];
        const char *val;                /* UTF-8 string or the raw token of a number / bool */
    } f[GB_MAX_FIELDS];
    char buf[GB_BUF_LEN];               /* storage for the values */
} gb_msg_t;

gb_line_kind_t gb_parse_line(const char *line, size_t len, gb_msg_t *msg);

/* NULL if the key is missing */
const char *gb_get(const gb_msg_t *msg, const char *key);
const char *gb_get_str(const gb_msg_t *msg, const char *key, const char *def);
long gb_get_int(const gb_msg_t *msg, const char *key, long def);

/* JSON-escapes src into dst (for lines sent to the phone); always NUL-terminates */
void gb_escape(char *dst, size_t size, const char *src);
