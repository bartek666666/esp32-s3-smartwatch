#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "time_service.h"
#include "qmi8658.h"

#define RAD_TO_DEG  57.29578f
#define ONE_G       9.807f

static void print_time(void)
{
    const time_t now = time(NULL);
    struct tm local, utc;
    localtime_r(&now, &local);
    gmtime_r(&now, &utc);
    char lbuf[40], ubuf[40];
    strftime(lbuf, sizeof(lbuf), "%Y-%m-%d %H:%M:%S %Z", &local);
    strftime(ubuf, sizeof(ubuf), "%Y-%m-%d %H:%M:%S", &utc);
    printf("lokalny: %s\nUTC:     %s\nważny:   %s\n", lbuf, ubuf, time_service_is_valid() ? "tak" : "NIE");
}

/* time | time set YYYY-MM-DD HH:MM:SS (local time) */
static int cmd_time(int argc, char **argv)
{
    if (argc == 1) {
        print_time();
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "set") == 0) {
        struct tm t = {0};
        if (sscanf(argv[2], "%d-%d-%d", &t.tm_year, &t.tm_mon, &t.tm_mday) != 3 ||
            sscanf(argv[3], "%d:%d:%d", &t.tm_hour, &t.tm_min, &t.tm_sec) != 3) {
            printf("Format: time set YYYY-MM-DD HH:MM:SS\n");
            return 1;
        }
        t.tm_year -= 1900;
        t.tm_mon -= 1;
        t.tm_isdst = -1;   /* let the TZ rules decide CET/CEST */
        const time_t utc = mktime(&t);
        if (utc == (time_t)-1 || t.tm_year < 100 || t.tm_year >= 200) {
            printf("Niepoprawna data (zakres 2000-2099)\n");
            return 1;
        }
        if (time_service_set_utc(utc) != ESP_OK) {
            printf("Czas systemowy ustawiony, ale zapis do RTC nieudany\n");
        }
        print_time();
        return 0;
    }
    printf("Użycie: time | time set YYYY-MM-DD HH:MM:SS\n");
    return 1;
}

static int cmd_imu(int argc, char **argv)
{
    if (!qmi8658_is_ready()) {
        printf("IMU niegotowe (kalibracja albo brak odpowiedzi)\n");
        return 1;
    }
    float acc[3], gyro[3];
    qmi8658_read_xyz(acc, gyro);
    printf("acc [g]:    x=%6.3f y=%6.3f z=%6.3f\n", acc[0] / ONE_G, acc[1] / ONE_G, acc[2] / ONE_G);
    printf("gyro [dps]: x=%6.2f y=%6.2f z=%6.2f\n", gyro[0] * RAD_TO_DEG, gyro[1] * RAD_TO_DEG,
           gyro[2] * RAD_TO_DEG);
    return 0;
}

static int cmd_heap(int argc, char **argv)
{
    printf("internal: %u B (min %u), PSRAM: %u B (min %u)\n",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
    return 0;
}

void cli_register_builtin(void)
{
    static const esp_console_cmd_t cmds[] = {
        {.command = "time", .help = "Pokaż czas; 'time set YYYY-MM-DD HH:MM:SS' ustawia czas lokalny", .func = cmd_time},
        {.command = "imu", .help = "Odczyt akcelerometru i żyroskopu", .func = cmd_imu},
        {.command = "heap", .help = "Wolna pamięć internal/PSRAM", .func = cmd_heap},
    };
    for (int i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        esp_console_cmd_register(&cmds[i]);
    }
}
