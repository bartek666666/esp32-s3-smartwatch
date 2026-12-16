/*
 * lv_os_get_idle_percent() for dual-core ESP32-S3 (LV_OS_IDLE_PERCENT_CUSTOM).
 * LVGL's FreeRTOS version needs a non-SMP kernel. Returns idle % of the BUSIEST core
 * since the last call, so the perf monitor shows the real headroom of the rendering core.
 */
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

uint32_t lv_os_get_idle_percent(void)
{
    static configRUN_TIME_COUNTER_TYPE last_idle[portNUM_PROCESSORS];
    static int64_t last_time;

    const int64_t now = esp_timer_get_time();   /* run time stats use esp_timer (us) */
    const int64_t dt = now - last_time;
    uint32_t min_idle = 100;

    for (int core = 0; core < portNUM_PROCESSORS; core++) {
        const configRUN_TIME_COUNTER_TYPE idle = ulTaskGetIdleRunTimeCounterForCore(core);
        if (last_time != 0 && dt > 0) {
            uint32_t pct = (uint32_t)(((int64_t)(idle - last_idle[core]) * 100) / dt);
            if (pct < min_idle) {
                min_idle = pct > 100 ? 100 : pct;
            }
        }
        last_idle[core] = idle;
    }
    last_time = now;
    return min_idle;
}
