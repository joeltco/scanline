/*
 * USB HID Boot-Protocol Keyboard Decoder & Event Queue for Scanline.
 * Decodes standard 8-byte boot keyboard reports (modifiers, reserved, key1..key6)
 * with 6KRO rollover handling, Shift/CapsLock, printable US ASCII (0x20..0x7E),
 * navigation/edit keys, and 60Hz key-repeat.
 */
#include "usbkey.h"
#include <string.h>

static usbkey_state_t g_usbkey;

static bool key_in_list(const uint8_t keys[6], uint8_t code)
{
    for (int i = 0; i < 6; i++) {
        if (keys[i] == code) return true;
    }
    return false;
}

static bool is_repeatable(usbkey_kind_t kind)
{
    return kind == USBKEY_CHAR ||
           kind == USBKEY_BACKSPACE ||
           kind == USBKEY_DELETE ||
           kind == USBKEY_LEFT ||
           kind == USBKEY_RIGHT ||
           kind == USBKEY_UP ||
           kind == USBKEY_DOWN;
}

static void push_ev(usbkey_state_t *st, const usbkey_event_t *ev)
{
    if (!st || !ev || ev->kind == USBKEY_NONE) return;
    uint8_t next_tail = (uint8_t)((st->q_tail + 1u) % USBKEY_QUEUE_CAP);
    if (next_tail == st->q_head) {
        /* Drop oldest event on overflow so newest keystrokes are preserved */
        st->q_head = (uint8_t)((st->q_head + 1u) % USBKEY_QUEUE_CAP);
    }
    st->queue[st->q_tail] = *ev;
    st->q_tail = next_tail;
}

void usbkey_state_init(usbkey_state_t *st)
{
    if (!st) return;
    memset(st, 0, sizeof *st);
}

bool usbkey_decode_scancode(uint8_t scancode, uint8_t modifiers, bool capslock,
                            usbkey_event_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->scancode = scancode;
    out->modifiers = modifiers;

    if (scancode < 0x04) return false;

    bool shift = (modifiers & (USBKEY_MOD_LSHIFT | USBKEY_MOD_RSHIFT)) != 0;

    /* Letters a..z (HID 0x04..0x1D) — Shift XOR CapsLock */
    if (scancode >= 0x04 && scancode <= 0x1D) {
        bool upper = shift ^ capslock;
        out->kind = USBKEY_CHAR;
        out->ch = (char)((upper ? 'A' : 'a') + (scancode - 0x04));
        return true;
    }

    /* Number row 1..9, 0 (HID 0x1E..0x27) — Shift only, NOT CapsLock */
    if (scancode >= 0x1E && scancode <= 0x27) {
        static const char unshifted[10] = { '1','2','3','4','5','6','7','8','9','0' };
        static const char shifted[10]   = { '!','@','#','$','%','^','&','*','(',')' };
        out->kind = USBKEY_CHAR;
        out->ch = shift ? shifted[scancode - 0x1E] : unshifted[scancode - 0x1E];
        return true;
    }

    switch (scancode) {
    case 0x28: out->kind = USBKEY_ENTER;     return true;
    case 0x29: out->kind = USBKEY_ESC;       return true;
    case 0x2A: out->kind = USBKEY_BACKSPACE; return true;
    case 0x2B: out->kind = USBKEY_TAB;       return true;
    case 0x2C: out->kind = USBKEY_CHAR; out->ch = ' ';                  return true;
    case 0x2D: out->kind = USBKEY_CHAR; out->ch = shift ? '_' : '-';    return true;
    case 0x2E: out->kind = USBKEY_CHAR; out->ch = shift ? '+' : '=';    return true;
    case 0x2F: out->kind = USBKEY_CHAR; out->ch = shift ? '{' : '[';    return true;
    case 0x30: out->kind = USBKEY_CHAR; out->ch = shift ? '}' : ']';    return true;
    case 0x31: out->kind = USBKEY_CHAR; out->ch = shift ? '|' : '\\';   return true;
    case 0x32: out->kind = USBKEY_CHAR; out->ch = shift ? '~' : '#';    return true;
    case 0x33: out->kind = USBKEY_CHAR; out->ch = shift ? ':' : ';';    return true;
    case 0x34: out->kind = USBKEY_CHAR; out->ch = shift ? '"' : '\'';   return true;
    case 0x35: out->kind = USBKEY_CHAR; out->ch = shift ? '~' : '`';    return true;
    case 0x36: out->kind = USBKEY_CHAR; out->ch = shift ? '<' : ',';    return true;
    case 0x37: out->kind = USBKEY_CHAR; out->ch = shift ? '>' : '.';    return true;
    case 0x38: out->kind = USBKEY_CHAR; out->ch = shift ? '?' : '/';    return true;
    case 0x4A: out->kind = USBKEY_HOME;      return true;
    case 0x4C: out->kind = USBKEY_DELETE;    return true;
    case 0x4D: out->kind = USBKEY_END;       return true;
    case 0x4F: out->kind = USBKEY_RIGHT;     return true;
    case 0x50: out->kind = USBKEY_LEFT;      return true;
    case 0x51: out->kind = USBKEY_DOWN;      return true;
    case 0x52: out->kind = USBKEY_UP;        return true;
    /* Keypad operators, Enter & digits for full-size keyboards */
    case 0x54: out->kind = USBKEY_CHAR; out->ch = '/'; return true;
    case 0x55: out->kind = USBKEY_CHAR; out->ch = '*'; return true;
    case 0x56: out->kind = USBKEY_CHAR; out->ch = '-'; return true;
    case 0x57: out->kind = USBKEY_CHAR; out->ch = '+'; return true;
    case 0x58: out->kind = USBKEY_ENTER;               return true;
    case 0x62: out->kind = USBKEY_CHAR; out->ch = '0'; return true;
    case 0x63: out->kind = USBKEY_CHAR; out->ch = '.'; return true;
    default:
        if (scancode >= 0x59 && scancode <= 0x61) {
            out->kind = USBKEY_CHAR;
            out->ch = (char)('1' + (scancode - 0x59));
            return true;
        }
        return false;
    }
}

void usbkey_state_feed_report(usbkey_state_t *st, const uint8_t *report, int len)
{
    if (!st || !report || len < 8) return;

    uint8_t mods = report[0];
    const uint8_t *keys = report + 2;

    /* Ignore phantom/error rollover reports (0x01 ErrorRollOver, 0x02 POSTFail, 0x03 ErrorUndefined) */
    for (int i = 0; i < 6; i++) {
        if (keys[i] >= 0x01 && keys[i] <= 0x03)
            return;
    }

    /* Detect newly pressed keys (present now, absent in prev_keys) */
    for (int i = 0; i < 6; i++) {
        uint8_t code = keys[i];
        if (code < 0x04) continue;
        if (key_in_list(st->prev_keys, code)) continue;

        /* Toggle CapsLock on key-down edge */
        if (code == 0x39) {
            st->capslock = !st->capslock;
            continue;
        }

        usbkey_event_t ev;
        if (usbkey_decode_scancode(code, mods, st->capslock, &ev)) {
            push_ev(st, &ev);
            if (is_repeatable(ev.kind)) {
                st->repeat_code = code;
                st->repeat_ticks = 0;
            } else {
                st->repeat_code = 0;
                st->repeat_ticks = 0;
            }
        }
    }

    /* If the repeating key was released, stop repeating */
    if (st->repeat_code && !key_in_list(keys, st->repeat_code)) {
        st->repeat_code = 0;
        st->repeat_ticks = 0;
    }

    memcpy(st->prev_keys, keys, 6);
    st->prev_mods = mods;
}

void usbkey_state_tick(usbkey_state_t *st)
{
    if (!st || !st->repeat_code) return;
    if (!key_in_list(st->prev_keys, st->repeat_code)) {
        st->repeat_code = 0;
        st->repeat_ticks = 0;
        return;
    }
    st->repeat_ticks++;
    if (st->repeat_ticks >= USBKEY_REPEAT_DELAY &&
        ((st->repeat_ticks - USBKEY_REPEAT_DELAY) % USBKEY_REPEAT_RATE) == 0) {
        usbkey_event_t ev;
        if (usbkey_decode_scancode(st->repeat_code, st->prev_mods, st->capslock, &ev)) {
            push_ev(st, &ev);
        }
    }
}

bool usbkey_state_pop(usbkey_state_t *st, usbkey_event_t *out)
{
    if (!st || st->q_head == st->q_tail) return false;
    if (out) *out = st->queue[st->q_head];
    st->q_head = (uint8_t)((st->q_head + 1u) % USBKEY_QUEUE_CAP);
    return true;
}

int usbkey_state_pending(const usbkey_state_t *st)
{
    if (!st) return 0;
    return (int)((st->q_tail + USBKEY_QUEUE_CAP - st->q_head) % USBKEY_QUEUE_CAP);
}

void usbkey_reset(void)
{
    usbkey_state_init(&g_usbkey);
}

void usbkey_set_connected(bool connected)
{
    bool was = g_usbkey.connected;
    g_usbkey.connected = connected;
    if (was && !connected) {
        /* Clear stuck keys on unplug while preserving any queued events */
        memset(g_usbkey.prev_keys, 0, sizeof g_usbkey.prev_keys);
        g_usbkey.prev_mods = 0;
        g_usbkey.repeat_code = 0;
        g_usbkey.repeat_ticks = 0;
    }
}

bool usbkey_connected(void)
{
    return g_usbkey.connected;
}

bool usbkey_capslock(void)
{
    return g_usbkey.capslock;
}

void usbkey_feed_report(const uint8_t *report, int len)
{
    usbkey_state_feed_report(&g_usbkey, report, len);
}

void usbkey_tick(void)
{
    usbkey_state_tick(&g_usbkey);
}

bool usbkey_pop(usbkey_event_t *out)
{
    return usbkey_state_pop(&g_usbkey, out);
}

int usbkey_pending(void)
{
    return usbkey_state_pending(&g_usbkey);
}

void usbkey_push_event(const usbkey_event_t *ev)
{
    push_ev(&g_usbkey, ev);
}
