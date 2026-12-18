#pragma once

/* USB modes (switch the USB PHY away from the console; leaving = restart):
 * DYSK USB - the SD card shows up as a disk on the computer (MSC device). */
void usb_disk_open(void);
