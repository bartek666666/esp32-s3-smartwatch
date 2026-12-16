#pragma once

#include <stdint.h>

#define LCD_ID_SH8601   0x86
#define LCD_ID_CO5300   0xFF

/* Bit-banged read of panel ID (reg 0xDA). Must run before the SPI bus is initialized. */
uint8_t lcd_id_read(void);
