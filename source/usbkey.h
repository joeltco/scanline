#ifndef USBKEY_H
#define USBKEY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USBKEY_QUEUE_CAP    32
#define USBKEY_REPEAT_DELAY 24  /* ~400ms at 60Hz */
#define USBKEY_REPEAT_RATE  3   /* ~20Hz repeat at 60Hz */

/* Standard USB HID boot-protocol modifier bits (byte 0 of 8-byte report) */
enum {
    USBKEY_MOD_LCTRL  = 1 << 0,
    USBKEY_MOD_LSHIFT = 1 << 1,
    USBKEY_MOD_LALT   = 1 << 2,
    USBKEY_MOD_LGUI   = 1 << 3,
    USBKEY_MOD_RCTRL  = 1 << 4,
    USBKEY_MOD_RSHIFT = 1 << 5,
    USBKEY_MOD_RALT   = 1 << 6,
    USBKEY_MOD_RGUI   = 1 << 7,
};

typedef enum {
    USBKEY_NONE = 0,
    USBKEY_CHAR,
    USBKEY_BACKSPACE,
    USBKEY_ENTER,
    USBKEY_ESC,
    USBKEY_TAB,
    USBKEY_LEFT,
    USBKEY_RIGHT,
    USBKEY_UP,
    USBKEY_DOWN,
    USBKEY_DELETE,
    USBKEY_HOME,
    USBKEY_END,
} usbkey_kind_t;

typedef struct {
    usbkey_kind_t kind;
    char ch;           /* printable US ASCII (0x20..0x7E) for USBKEY_CHAR, else 0 */
    uint8_t scancode;  /* USB HID Keyboard/Keypad usage ID */
    uint8_t modifiers; /* USB HID modifier bitmask */
} usbkey_event_t;

typedef struct {
    uint8_t prev_keys[6];
    uint8_t prev_mods;
    bool capslock;
    uint8_t repeat_code;
    uint16_t repeat_ticks;
    usbkey_event_t queue[USBKEY_QUEUE_CAP];
    uint8_t q_head;
    uint8_t q_tail;
    bool connected;
} usbkey_state_t;

/* Pure state-machine API (used by host tests and global singleton) */
void usbkey_state_init(usbkey_state_t *st);
bool usbkey_decode_scancode(uint8_t scancode, uint8_t modifiers, bool capslock,
                            usbkey_event_t *out);
void usbkey_state_feed_report(usbkey_state_t *st, const uint8_t *report, int len);
void usbkey_state_tick(usbkey_state_t *st);
bool usbkey_state_pop(usbkey_state_t *st, usbkey_event_t *out);
int  usbkey_state_pending(const usbkey_state_t *st);

/* Global runtime API (fed by IOS58 USB driver in usbpad.c) */
void usbkey_reset(void);
void usbkey_set_connected(bool connected);
bool usbkey_connected(void);
bool usbkey_capslock(void);
void usbkey_feed_report(const uint8_t *report, int len);
void usbkey_tick(void);
bool usbkey_pop(usbkey_event_t *out);
int  usbkey_pending(void);
void usbkey_push_event(const usbkey_event_t *ev);

#endif
