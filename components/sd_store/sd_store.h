#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_err.h"
#include "sd_protocol_types.h"

/*
 * microSD card (SDMMC 1-bit: CLK 41, CMD 39, D0 40) with FAT under /sd. Mounted at boot when a card
 * is present - NEVER formatted automatically (v0.2 formatted the card on any mount error).
 */
#define SD_STORE_ROOT   "/sd"

esp_err_t sd_store_init(void);
bool sd_store_ready(void);

/* Total / free bytes; false without a card. */
bool sd_store_space(uint64_t *total, uint64_t *free_bytes);

/* New CSV log /sd/logi/<prefix>_YYYYMMDD_HHMMSS.csv with a header line; path_out (optional, >= 48 B)
 * gets the file name for the UI. NULL without a card. Close with fclose(). */
FILE *sd_store_csv_open(const char *prefix, const char *header, char *path_out);

/* For the USB disk mode: unmount FAT and hand the raw card over (re-initialised). NULL on error. */
sdmmc_card_t *sd_store_take_card(void);
