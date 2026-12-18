#pragma once

/* USB modes (switch the USB PHY away from the console; leaving = restart):
 * DYSK USB - the SD card shows up as a disk on the computer (MSC device);
 * PENDRIVE - the watch is the USB host and reads a flash drive (needs external 5 V for it). */
void usb_disk_open(void);
void usb_pendrive_open(void);
void usb_modes_init(void);              /* console command "usblog" */
