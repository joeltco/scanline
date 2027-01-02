#ifndef USBPAD_H
#define USBPAD_H
#include <stddef.h>
enum { USBPAD_UP = 1, USBPAD_DOWN = 2, USBPAD_LEFT = 4, USBPAD_RIGHT = 8, USBPAD_A = 16, USBPAD_B = 32,
       USBPAD_TABL = 64, USBPAD_TABR = 128, USBPAD_HOME = 256, USBPAD_ZL = 512, USBPAD_ZR = 1024,
       USBPAD_SELECT = 32768, USBPAD_START = 65536 };
enum { USBPAD_X = 1, USBPAD_Y = 2 };
void usbpad_init(void);
int  usbpad_active(void); /* extra button and analog activity for idle detection */
int  usbpad_read(void);      /* held buttons, same bit layout as the menu's K_* keys */
int  usbpad_extra(void);     /* held extra buttons (X/Square, Y/Triangle) across connected USB pads */
int  usbpad_ready(int slot); /* non-zero once slot has an open pad with at least one report */
int  usbpad_slot_keys(int slot); /* mapped K_* keys for a single slot */
unsigned usbpad_buttons(int slot); /* raw digital buttons for the opening screen */
int  usbpad_count(void);
int  usbpad_kbd_count(void);
void usbpad_record_boot(int boot_ios, int boot_ven, int boot_hid, int reloaded);
int  usbpad_diag(char *out, size_t out_sz);
void usbpad_shutdown(void);
#endif
