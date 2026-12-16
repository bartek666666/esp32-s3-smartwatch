#pragma once

#include "driver/gpio.h"

/* Waveshare ESP32-S3-Touch-AMOLED-1.43 */

/* AMOLED QSPI (SH8601 / CO5300) */
#define BOARD_LCD_CS        GPIO_NUM_9
#define BOARD_LCD_PCLK      GPIO_NUM_10
#define BOARD_LCD_D0        GPIO_NUM_11
#define BOARD_LCD_D1        GPIO_NUM_12
#define BOARD_LCD_D2        GPIO_NUM_13
#define BOARD_LCD_D3        GPIO_NUM_14
#define BOARD_LCD_RST       GPIO_NUM_21
#define BOARD_LCD_PWREN     GPIO_NUM_42
#define BOARD_LCD_H_RES     466
#define BOARD_LCD_V_RES     466

/* Shared I2C: touch FT3168 (0x38), RTC PCF85063 (0x51), IMU QMI8658 (0x6B) */
#define BOARD_I2C_SDA       GPIO_NUM_47
#define BOARD_I2C_SCL       GPIO_NUM_48
#define BOARD_I2C_FREQ_HZ   400000

/* SD card, SDMMC 1-bit */
#define BOARD_SD_CLK        GPIO_NUM_41
#define BOARD_SD_CMD        GPIO_NUM_39
#define BOARD_SD_D0         GPIO_NUM_40

/* Misc */
#define BOARD_BTN_BOOT      GPIO_NUM_0
#define BOARD_BAT_ADC_CH    3   /* ADC1 channel 3, divider x3 */
