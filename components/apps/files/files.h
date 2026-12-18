#pragma once

/* File browser for the SD card (NARZĘDZIA -> PLIKI SD): folders, text preview, delete. */
void files_open(void);

/* Same browser from another mount point (e.g. "/usb"); on_back runs when the list is left. */
void files_open_at(const char *root, const char *title, void (*on_back)(void));
