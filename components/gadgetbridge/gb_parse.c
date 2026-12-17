#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gb_parse.h"

typedef struct {
    const char *p, *end;
    char *out, *out_end;
} cursor_t;

static void skip_ws(cursor_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) {
        c->p++;
    }
}

static bool eat(cursor_t *c, char ch)
{
    skip_ws(c);
    if (c->p < c->end && *c->p == ch) {
        c->p++;
        return true;
    }
    return false;
}

/* Appends one code point as UTF-8; drops control chars except '\n', non-BMP -> '?' */
static void put_cp(cursor_t *c, uint32_t cp)
{
    char tmp[3];
    int n;
    if (cp < 0x20 && cp != '\n') {
        return;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) {
        cp = '?';
    }
    if (cp < 0x80) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    }
    if (c->out + n < c->out_end) {      /* keep room for the terminating NUL */
        memcpy(c->out, tmp, n);
        c->out += n;
    }
}

static int hex_val(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

/* Reads exactly n hex digits; -1 if malformed */
static long read_hex(cursor_t *c, int n)
{
    long v = 0;
    for (int i = 0; i < n; i++) {
        if (c->p >= c->end || hex_val(*c->p) < 0) {
            return -1;
        }
        v = v * 16 + hex_val(*c->p++);
    }
    return v;
}

/* Quoted string (c->p at the quote) decoded into the output; false if unterminated */
static bool read_string(cursor_t *c)
{
    const char quote = *c->p++;
    while (c->p < c->end) {
        const unsigned char ch = (unsigned char)*c->p++;
        if (ch == (unsigned char)quote) {
            return true;
        }
        if (ch != '\\') {
            put_cp(c, ch);              /* raw byte = ISO-8859-1 code point */
            continue;
        }
        if (c->p >= c->end) {
            return false;
        }
        const char e = *c->p++;
        long v;
        switch (e) {
        case 'n': put_cp(c, '\n'); break;
        case 't': put_cp(c, ' '); break;
        case 'r': case 'b': case 'f': case 'v': break;
        case 'x':
            v = read_hex(c, 2);
            put_cp(c, v < 0 ? '?' : (uint32_t)v);
            break;
        case 'u':
            v = read_hex(c, 4);
            if (v >= 0xD800 && v <= 0xDBFF && c->end - c->p >= 6 && c->p[0] == '\\' && c->p[1] == 'u') {
                c->p += 2;
                read_hex(c, 4);         /* low surrogate: the pair is an emoji -> '?' */
            }
            put_cp(c, v < 0 ? '?' : (uint32_t)v);
            break;
        default:
            if (e >= '0' && e <= '7') { /* Espruino octal: \N, \NN */
                v = e - '0';
                if (c->p < c->end && *c->p >= '0' && *c->p <= '7') {
                    v = v * 8 + (*c->p++ - '0');
                }
                put_cp(c, (uint32_t)v);
            } else {
                put_cp(c, (unsigned char)e);    /* \" \\ \/ \' ... */
            }
            break;
        }
    }
    return false;
}

static int b64_val(char ch)
{
    if (ch >= 'A' && ch <= 'Z') {
        return ch - 'A';
    }
    if (ch >= 'a' && ch <= 'z') {
        return ch - 'a' + 26;
    }
    if (ch >= '0' && ch <= '9') {
        return ch - '0' + 52;
    }
    return ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

/* atob("...") (c->p after "atob"): base64 of ISO-8859-1 bytes */
static bool read_atob(cursor_t *c)
{
    if (!eat(c, '(')) {
        return false;
    }
    skip_ws(c);
    if (c->p >= c->end || (*c->p != '"' && *c->p != '\'')) {
        return false;
    }
    const char quote = *c->p++;
    uint32_t acc = 0;
    int bits = 0;
    while (c->p < c->end && *c->p != quote) {
        const int v = b64_val(*c->p++);
        if (v < 0) {
            continue;                   /* '=' padding, whitespace */
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            put_cp(c, (acc >> bits) & 0xFF);
        }
    }
    if (c->p >= c->end) {
        return false;
    }
    c->p++;
    return eat(c, ')');
}

/* Skips a nested object / array, respecting strings */
static bool skip_nested(cursor_t *c)
{
    int depth = 0;
    while (c->p < c->end) {
        const char ch = *c->p;
        if (ch == '"' || ch == '\'') {
            char *saved = c->out;
            if (!read_string(c)) {
                return false;
            }
            c->out = saved;             /* discard the decoded text */
            continue;
        }
        c->p++;
        if (ch == '{' || ch == '[') {
            depth++;
        } else if (ch == '}' || ch == ']') {
            if (--depth == 0) {
                return true;
            }
        }
    }
    return false;
}

static bool is_ident(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' ||
           ch == '-' || ch == '.' || ch == '+';
}

/* Flat object: {"key":value,...}; c->p after '{' */
static bool read_object(cursor_t *c, gb_msg_t *msg)
{
    if (eat(c, '}')) {
        return true;
    }
    for (;;) {
        /* key: quoted or a bare identifier */
        skip_ws(c);
        char key[GB_KEY_LEN] = "";
        if (c->p < c->end && (*c->p == '"' || *c->p == '\'')) {
            char *start = c->out;
            if (!read_string(c)) {
                return false;
            }
            const size_t n = (size_t)(c->out - start) < GB_KEY_LEN - 1 ? (size_t)(c->out - start) : GB_KEY_LEN - 1;
            memcpy(key, start, n);
            key[n] = '\0';
            c->out = start;
        } else {
            size_t n = 0;
            while (c->p < c->end && is_ident(*c->p)) {
                if (n < GB_KEY_LEN - 1) {
                    key[n++] = *c->p;
                }
                c->p++;
            }
            key[n] = '\0';
            if (n == 0) {
                return false;
            }
        }
        if (!eat(c, ':')) {
            return false;
        }

        /* value */
        skip_ws(c);
        if (c->p >= c->end) {
            return false;
        }
        char *start = c->out;
        bool store = true;
        if (*c->p == '"' || *c->p == '\'') {
            if (!read_string(c)) {
                return false;
            }
        } else if (*c->p == '{' || *c->p == '[') {
            if (!skip_nested(c)) {
                return false;
            }
            store = false;
        } else if (c->end - c->p >= 4 && strncmp(c->p, "atob", 4) == 0) {
            c->p += 4;
            if (!read_atob(c)) {
                return false;
            }
        } else {
            while (c->p < c->end && is_ident(*c->p)) {      /* number / true / false / null */
                put_cp(c, (unsigned char)*c->p++);
            }
            if (c->out == start) {
                return false;
            }
        }
        if (c->out >= c->out_end) {
            return false;
        }
        *c->out++ = '\0';
        if (store && msg->count < GB_MAX_FIELDS) {
            strcpy(msg->f[msg->count].key, key);
            msg->f[msg->count].val = start;
            msg->count++;
        } else {
            c->out = start;
        }

        if (eat(c, ',')) {
            continue;
        }
        return eat(c, '}');
    }
}

gb_line_kind_t gb_parse_line(const char *line, size_t len, gb_msg_t *msg)
{
    msg->count = 0;
    msg->time = 0;
    cursor_t c = {.p = line, .end = line + len, .out = msg->buf, .out_end = msg->buf + sizeof(msg->buf)};
    while (c.p < c.end && (*c.p == 0x10 || *c.p == ' ' || *c.p == '\r')) {
        c.p++;
    }
    const size_t rest = (size_t)(c.end - c.p);
    if (rest > 8 && strncmp(c.p, "setTime(", 8) == 0) {
        char num[24];
        size_t n = 0;
        c.p += 8;
        while (c.p < c.end && n < sizeof(num) - 1 && ((*c.p >= '0' && *c.p <= '9') || *c.p == '-')) {
            num[n++] = *c.p++;
        }
        num[n] = '\0';
        if (n == 0) {
            return GB_LINE_NONE;
        }
        msg->time = strtoll(num, NULL, 10);
        return GB_LINE_SETTIME;
    }
    if (rest > 3 && strncmp(c.p, "GB(", 3) == 0) {
        c.p += 3;
        if (eat(&c, '{') && read_object(&c, msg) && gb_get(msg, "t")) {
            return GB_LINE_MSG;
        }
    }
    msg->count = 0;
    return GB_LINE_NONE;
}

const char *gb_get(const gb_msg_t *msg, const char *key)
{
    for (int i = 0; i < msg->count; i++) {
        if (strcmp(msg->f[i].key, key) == 0) {
            return msg->f[i].val;
        }
    }
    return NULL;
}

const char *gb_get_str(const gb_msg_t *msg, const char *key, const char *def)
{
    const char *v = gb_get(msg, key);
    return v ? v : def;
}

long gb_get_int(const gb_msg_t *msg, const char *key, long def)
{
    const char *v = gb_get(msg, key);
    if (!v) {
        return def;
    }
    char *end;
    const double d = strtod(v, &end);
    return end == v ? def : (long)d;
}

void gb_escape(char *dst, size_t size, const char *src)
{
    size_t o = 0;
    const unsigned char *s = (const unsigned char *)src;
    while (*s && o + 7 < size) {
        uint32_t cp = *s++;
        if (cp >= 0xE0 && s[0] && s[1]) {
            cp = ((cp & 0x0F) << 12) | ((s[0] & 0x3F) << 6) | (s[1] & 0x3F);
            s += 2;
        } else if (cp >= 0xC0 && s[0]) {
            cp = ((cp & 0x1F) << 6) | (s[0] & 0x3F);
            s += 1;
        }
        if (cp == '"' || cp == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)cp;
        } else if (cp < 0x20 || cp >= 0x80) {
            o += (size_t)snprintf(dst + o, size - o, "\\u%04x", (unsigned)cp);
        } else {
            dst[o++] = (char)cp;
        }
    }
    dst[o] = '\0';
}
