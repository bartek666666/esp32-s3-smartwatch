#include "board_battery.h"
#include "board_pins.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_check.h"

#define BAT_DIVIDER     3
#define BAT_SAMPLES     8

static const char *TAG = "board_battery";
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;

esp_err_t board_battery_init(void)
{
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit, &s_adc), TAG, "unit");
    const adc_oneshot_chan_cfg_t ch = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, BOARD_BAT_ADC_CH, &ch), TAG, "channel");
    const adc_cali_curve_fitting_config_t cali = {
        .unit_id = ADC_UNIT_1,
        .chan = BOARD_BAT_ADC_CH,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_RETURN_ON_ERROR(adc_cali_create_scheme_curve_fitting(&cali, &s_cali), TAG, "cali");
    return ESP_OK;
}

uint32_t board_battery_mv(void)
{
    if (!s_adc) {
        return 0;
    }
    uint32_t sum = 0;
    int n = 0;
    for (int i = 0; i < BAT_SAMPLES; i++) {
        int raw, mv;
        if (adc_oneshot_read(s_adc, BOARD_BAT_ADC_CH, &raw) == ESP_OK &&
            adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) {
            sum += mv;
            n++;
        }
    }
    return n ? sum / n * BAT_DIVIDER : 0;
}

uint8_t board_battery_percent(uint32_t mv)
{
    /* resting LiPo curve, linear between points */
    static const uint16_t pts[][2] = {
        {4200, 100}, {4100, 90}, {4000, 78}, {3900, 63}, {3800, 48}, {3750, 38},
        {3700, 25}, {3650, 15}, {3600, 8}, {3500, 3}, {3300, 0},
    };
    if (mv >= pts[0][0]) {
        return 100;
    }
    for (int i = 1; i < sizeof(pts) / sizeof(pts[0]); i++) {
        if (mv >= pts[i][0]) {
            const uint32_t v0 = pts[i][0], v1 = pts[i - 1][0], p0 = pts[i][1], p1 = pts[i - 1][1];
            return p0 + (mv - v0) * (p1 - p0) / (v1 - v0);
        }
    }
    return 0;
}
