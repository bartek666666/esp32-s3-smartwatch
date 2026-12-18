#include <stdio.h>
#include <string.h>
#include "ble_decode.h"

#define AD_FLAGS        0x01
#define AD_UUID16_MORE  0x02
#define AD_UUID16_ALL   0x03
#define AD_NAME_SHORT   0x08
#define AD_NAME_FULL    0x09
#define AD_TX_POWER     0x0A
#define AD_APPEARANCE   0x19
#define AD_SVC_DATA16   0x16
#define AD_MFG          0xFF

bool ble_decode_en;
#define L(pl, en) (ble_decode_en ? (en) : (pl))

static void add(char *out, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

#include <stdarg.h>
static void add(char *out, size_t size, const char *fmt, ...)
{
    const size_t len = strlen(out);
    if (len + 1 >= size) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out + len, size - len, fmt, ap);
    va_end(ap);
}

const char *ble_company_name(int32_t id)
{
    static const struct {
        uint16_t id;
        const char *name;
    } known[] = {
        {0x004C, "APPLE"}, {0x0006, "MICROSOFT"}, {0x0075, "SAMSUNG"}, {0x00E0, "GOOGLE"},
        {0x038F, "XIAOMI"}, {0x027D, "HUAWEI"}, {0x0087, "GARMIN"}, {0x0059, "NORDIC"},
        {0x02E5, "ESPRESSIF"}, {0x012D, "SONY"}, {0x009E, "BOSE"}, {0x0157, "HUAMI"},
        {0x0171, "AMAZON"}, {0x0131, "CYPRESS"}, {0x000F, "BROADCOM"}, {0x001D, "QUALCOMM"},
        {0x0499, "RUUVI"}, {0x0822, "ADAFRUIT"}, {0x00D2, "DIALOG"}, {0x02FF, "SILABS"},
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (known[i].id == id) {
            return known[i].name;
        }
    }
    return "";
}

static const char *uuid16_name(uint16_t u)
{
    switch (u) {
    case 0x180A: return "DEVICE INFO";
    case 0x180D: return L("TĘTNO", "HEART RATE");
    case 0x180F: return L("BATERIA", "BATTERY");
    case 0x1812: return L("HID (KLAWIATURA/MYSZ)", "HID (KEYBOARD/MOUSE)");
    case 0x181A: return L("ŚRODOWISKO", "ENVIRONMENT");
    case 0x1826: return "FITNESS";
    case 0xFD5A: return "SAMSUNG SMARTTAG";
    case 0xFD6F: return "EXPOSURE NOTIFICATION";
    case 0xFE2C: return "GOOGLE FAST PAIR";
    case 0xFE33: return "CHIPOLO";
    case 0xFE9F: return "GOOGLE";
    case 0xFEAA: return "EDDYSTONE";
    case 0xFEEC: case 0xFEED: return "TILE";
    case 0xFCF1: return "GOOGLE FIND MY";
    default: return NULL;
    }
}

static const char *apple_type(uint8_t t)
{
    switch (t) {
    case 0x02: return "iBeacon";
    case 0x05: return "AirDrop";
    case 0x07: return "AirPods / Beats (parowanie)";
    case 0x09: return "AirPlay";
    case 0x0C: return "Handoff";
    case 0x0F: return "Nearby Action";
    case 0x10: return "Nearby Info (iPhone/iPad/Mac)";
    case 0x12: return "Find My";
    case 0x16: return "Nearby Interaction";
    default: return NULL;
    }
}

static const char *airpods_model(uint16_t m)
{
    switch (m) {
    case 0x0220: return "AirPods";
    case 0x0F20: return "AirPods 2";
    case 0x1320: return "AirPods 3";
    case 0x0E20: return "AirPods Pro";
    case 0x1420: return "AirPods Pro 2";
    case 0x0A20: return "AirPods Max";
    case 0x0520: return "BeatsX";
    case 0x0B20: return "Powerbeats Pro";
    case 0x1120: return "Beats Studio Buds";
    default: return NULL;
    }
}

static void decode_apple(const uint8_t *d, size_t n, char *out, size_t size)
{
    size_t i = 0;
    while (i + 2 <= n) {                /* Continuity: [type][len][payload]... */
        const uint8_t type = d[i], len = d[i + 1];
        const uint8_t *p = d + i + 2;
        if (i + 2 + len > n) {
            break;
        }
        const char *name = apple_type(type);
        if (type == 0x02 && len >= 21) {
            add(out, size, "IBEACON %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n"
                "  MAJOR %u  MINOR %u  TX %d dBm\n",
                p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15],
                p[16] << 8 | p[17], p[18] << 8 | p[19], (int8_t)p[20]);
        } else if (type == 0x07 && len >= 3) {
            const char *model = airpods_model(p[1] << 8 | p[2]);
            add(out, size, "APPLE: %s\n", model ? model : L("słuchawki Apple/Beats", "Apple/Beats headphones"));
        } else if (type == 0x12) {
            add(out, size, "APPLE FIND MY%s\n", len >= 0x19 ? L(" (z dala od właściciela)", " (away from owner)") : "");
        } else {
            add(out, size, "APPLE: %s\n", name ? name : "Continuity");
        }
        i += 2 + len;
    }
}

static void decode_eddystone(const uint8_t *p, size_t n, char *out, size_t size)
{
    static const char *const SCHEME[] = {"http://www.", "https://www.", "http://", "https://"};
    static const char *const EXP[] = {".com/", ".org/", ".edu/", ".net/", ".info/", ".biz/", ".gov/",
                                      ".com", ".org", ".edu", ".net", ".info", ".biz", ".gov"};
    if (n < 1) {
        return;
    }
    if (p[0] == 0x00 && n >= 18) {
        add(out, size, "EDDYSTONE UID TX %d\n  NS ", (int8_t)p[1]);
        for (int i = 2; i < 12; i++) {
            add(out, size, "%02X", p[i]);
        }
        add(out, size, "\n  ID ");
        for (int i = 12; i < 18; i++) {
            add(out, size, "%02X", p[i]);
        }
        add(out, size, "\n");
    } else if (p[0] == 0x10 && n >= 3) {
        add(out, size, "EDDYSTONE URL %s", p[2] < 4 ? SCHEME[p[2]] : "?");
        for (size_t i = 3; i < n; i++) {
            if (p[i] < sizeof(EXP) / sizeof(EXP[0])) {
                add(out, size, "%s", EXP[p[i]]);
            } else if (p[i] >= 0x21 && p[i] < 0x7F) {
                add(out, size, "%c", p[i]);
            }
        }
        add(out, size, "\n");
    } else if (p[0] == 0x20 && n >= 14) {
        add(out, size, L("EDDYSTONE TLM BAT %u mV  %d.%02u C\n  ADV %lu  CZAS %lu s\n", "EDDYSTONE TLM BAT %u mV  %d.%02u C\n  ADV %lu  TIME %lu s\n"), p[2] << 8 | p[3], (int8_t)p[4],
            p[5] * 100 / 256, (unsigned long)((uint32_t)p[6] << 24 | p[7] << 16 | p[8] << 8 | p[9]),
            (unsigned long)(((uint32_t)p[10] << 24 | p[11] << 16 | p[12] << 8 | p[13]) / 10));
    } else {
        add(out, size, L("EDDYSTONE typ 0x%02X\n", "EDDYSTONE type 0x%02X\n"), p[0]);
    }
}

void ble_decode(const uint8_t *data, size_t len, char *out, size_t size)
{
    size_t i = 0;
    while (i + 1 < len) {
        const uint8_t l = data[i];
        if (l == 0 || i + 1 + l > len) {
            break;
        }
        const uint8_t type = data[i + 1];
        const uint8_t *p = data + i + 2;
        const size_t n = l - 1;
        switch (type) {
        case AD_FLAGS:
            break;
        case AD_NAME_SHORT:
        case AD_NAME_FULL:
            add(out, size, L("NAZWA %.*s\n", "NAME %.*s\n"), (int)n, (const char *)p);
            break;
        case AD_TX_POWER:
            if (n >= 1) {
                add(out, size, L("MOC TX %d dBm\n", "TX POWER %d dBm\n"), (int8_t)p[0]);
            }
            break;
        case AD_APPEARANCE:
            if (n >= 2) {
                add(out, size, L("WYGLĄD 0x%04X\n", "APPEARANCE 0x%04X\n"), p[0] | p[1] << 8);
            }
            break;
        case AD_UUID16_MORE:
        case AD_UUID16_ALL:
            for (size_t j = 0; j + 1 < n; j += 2) {
                const uint16_t u = p[j] | p[j + 1] << 8;
                const char *name = uuid16_name(u);
                add(out, size, L("USŁUGA 0x%04X%s%s\n", "SERVICE 0x%04X%s%s\n"), u, name ? " " : "", name ? name : "");
            }
            break;
        case AD_SVC_DATA16:
            if (n >= 2) {
                const uint16_t u = p[0] | p[1] << 8;
                if (u == 0xFEAA) {
                    decode_eddystone(p + 2, n - 2, out, size);
                } else if (u == 0xFE2C && n >= 5) {
                    add(out, size, "GOOGLE FAST PAIR model %02X%02X%02X\n", p[2], p[3], p[4]);
                } else {
                    const char *name = uuid16_name(u);
                    add(out, size, L("DANE USŁUGI 0x%04X%s%s (%u B)\n", "SERVICE DATA 0x%04X%s%s (%u B)\n"), u, name ? " " : "", name ? name : "",
                        (unsigned)(n - 2));
                }
            }
            break;
        case AD_MFG:
            if (n >= 2) {
                const uint16_t c = p[0] | p[1] << 8;
                if (c == 0x004C) {
                    decode_apple(p + 2, n - 2, out, size);
                } else if (c == 0x0006 && n >= 3 && p[2] == 0x03) {
                    add(out, size, "MICROSOFT SWIFT PAIR\n");
                } else {
                    const char *name = ble_company_name(c);
                    add(out, size, L("PRODUCENT 0x%04X %s (%u B)\n", "MANUFACTURER 0x%04X %s (%u B)\n"), c, name, (unsigned)(n - 2));
                }
            }
            break;
        default:
            add(out, size, "AD 0x%02X (%u B)\n", type, (unsigned)n);
            break;
        }
        i += 1 + l;
    }
}

ble_tracker_t ble_tracker_kind(const uint8_t *data, size_t len)
{
    size_t i = 0;
    while (i + 1 < len) {
        const uint8_t l = data[i];
        if (l == 0 || i + 1 + l > len) {
            break;
        }
        const uint8_t type = data[i + 1];
        const uint8_t *p = data + i + 2;
        const size_t n = l - 1;
        if (type == AD_MFG && n >= 4 && p[0] == 0x4C && p[1] == 0x00 && p[2] == 0x12) {
            return p[3] >= 0x19 ? BLE_TRACKER_FINDMY_SEPARATED : BLE_TRACKER_FINDMY;
        }
        if ((type == AD_SVC_DATA16 || type == AD_UUID16_ALL || type == AD_UUID16_MORE) && n >= 2) {
            for (size_t j = 0; j + 1 < n; j += 2) {
                const uint16_t u = p[j] | p[j + 1] << 8;
                if (u == 0xFD5A) {
                    return BLE_TRACKER_SMARTTAG;
                }
                if (u == 0xFEED || u == 0xFEEC) {
                    return BLE_TRACKER_TILE;
                }
                if (u == 0xFE33) {
                    return BLE_TRACKER_CHIPOLO;
                }
                if (type == AD_SVC_DATA16) {
                    break;                      /* service data: only the first UUID matters */
                }
            }
        }
        i += 1 + l;
    }
    return BLE_TRACKER_NONE;
}

const char *ble_tracker_name(ble_tracker_t t)
{
    switch (t) {
    case BLE_TRACKER_FINDMY: return "APPLE FIND MY";
    case BLE_TRACKER_FINDMY_SEPARATED: return L("AIRTAG (BEZ WŁAŚCICIELA)", "AIRTAG (NO OWNER)");
    case BLE_TRACKER_SMARTTAG: return "SAMSUNG SMARTTAG";
    case BLE_TRACKER_TILE: return "TILE";
    case BLE_TRACKER_CHIPOLO: return "CHIPOLO";
    default: return "";
    }
}
