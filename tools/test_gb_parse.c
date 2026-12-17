/*
 * PC test of the Gadgetbridge line parser:
 *   gcc -Wall -Wextra -I components/gadgetbridge tools/test_gb_parse.c components/gadgetbridge/gb_parse.c -o /tmp/t && /tmp/t
 */
#include <stdio.h>
#include <string.h>
#include "gb_parse.h"

static int s_fail;

static void expect_str(const char *what, const char *got, const char *want)
{
    if (!got || strcmp(got, want) != 0) {
        printf("FAIL %s: got [%s] want [%s]\n", what, got ? got : "(null)", want);
        s_fail++;
    }
}

static gb_line_kind_t parse(const char *line, gb_msg_t *m)
{
    return gb_parse_line(line, strlen(line), m);
}

int main(void)
{
    static gb_msg_t m;

    /* setTime line as sent on connect */
    if (parse("\x10setTime(1766000000);E.setTimeZone(1.0);(s=>s&&(s.timezone=1,require('Storage')"
              ".write('setting.json',s)))(require('Storage').readJSON('setting.json',1))", &m) != GB_LINE_SETTIME ||
        m.time != 1766000000) {
        printf("FAIL setTime\n");
        s_fail++;
    }

    /* notify with \u (ą ł), \x (ó), raw Latin-1 byte (é = 0xE9), escaped quote, nested array */
    const char *n = "\x10GB({\"t\":\"notify\",\"id\":1234567,\"src\":\"Messenger\",\"title\":\"Pa\\u0142ka\","
                    "\"body\":\"Kr\\xf3tka \\\"wiadomo\\u015b\\u0107\\\" caf\xe9\\nnowa\",\"actions\":[{\"title\":\"x}\"}],"
                    "\"reply\":true})";
    if (parse(n, &m) != GB_LINE_MSG) {
        printf("FAIL notify kind\n");
        s_fail++;
    }
    expect_str("t", gb_get(&m, "t"), "notify");
    expect_str("src", gb_get(&m, "src"), "Messenger");
    expect_str("title", gb_get(&m, "title"), "Pałka");
    expect_str("body", gb_get(&m, "body"), "Krótka \"wiadomość\" café\nnowa");
    expect_str("reply", gb_get(&m, "reply"), "true");
    if (gb_get_int(&m, "id", 0) != 1234567) {
        printf("FAIL id\n");
        s_fail++;
    }
    if (gb_get(&m, "actions")) {
        printf("FAIL nested stored\n");
        s_fail++;
    }

    /* atob: "żółw" has ż (>255) so GB would use \u, but test Latin-1 "Zaż" -> use "Óla" = 0xD3 'l' 'a' */
    if (parse("GB({\"t\":\"musicinfo\",\"artist\":atob(\"02xh\"),\"track\":\"Utw\\xf3r\",\"dur\":215,\"c\":-1})", &m)
            != GB_LINE_MSG) {
        printf("FAIL musicinfo kind\n");
        s_fail++;
    }
    expect_str("artist atob", gb_get(&m, "artist"), "Óla");
    expect_str("track", gb_get(&m, "track"), "Utwór");
    if (gb_get_int(&m, "dur", 0) != 215 || gb_get_int(&m, "c", 0) != -1) {
        printf("FAIL dur/c\n");
        s_fail++;
    }

    /* emoji (surrogate pair) -> '?', bare keys, single quotes, float */
    parse("GB({t:'notify',title:'Hi \\ud83d\\ude00!',x:1.5})", &m);
    expect_str("emoji", gb_get(&m, "title"), "Hi ?!");
    expect_str("bare", gb_get(&m, "t"), "notify");
    if (gb_get_int(&m, "x", 0) != 1) {
        printf("FAIL float\n");
        s_fail++;
    }

    /* malformed / unknown lines must not crash and return NONE */
    const char *bad[] = {"", "\x10", "GB(", "GB({", "GB({\"t\":\"x", "GB({\"t\":\"x\",}", "GB({\"a\":1})",
                         "setTime()", "GB({\"t\":\"x\",\"b\":atob(\"ab", "GB({\"t\":\"x\",\"b\":[{]})", "hello"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (parse(bad[i], &m) != GB_LINE_NONE) {
            printf("FAIL bad[%zu] accepted\n", i);
            s_fail++;
        }
    }

    /* overlong body is truncated, not overflowing */
    static char big[6000];
    strcpy(big, "GB({\"t\":\"notify\",\"body\":\"");
    for (int i = 0; i < 700; i++) {
        strcat(big, "\\u0105");
    }
    strcat(big, "\"})");
    if (parse(big, &m) != GB_LINE_MSG || strlen(gb_get(&m, "body")) >= GB_BUF_LEN) {
        printf("FAIL big\n");
        s_fail++;
    }

    char esc[64];
    gb_escape(esc, sizeof(esc), "a\"b\\ż");
    expect_str("escape", esc, "a\\\"b\\\\\\u017c");

    printf(s_fail ? "%d FAILED\n" : "OK\n", s_fail);
    return s_fail != 0;
}
