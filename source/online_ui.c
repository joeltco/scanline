/*
 * Scanline Online — Pixel-Authentic 240p CRT UI Renderer & State Machine.
 * Matches all 4 approved mockups in mockups/ (01-lobby-browser, 02-waiting-room,
 * 03-player-tag, 04-online-pause) with strict 16px CRT safe-area enforcement
 * (all UI pixels strictly inside x:16..304, y:16..224).
 */
#include "online_ui.h"
#include "font8x8_basic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Exact Scanline Online palette matching mockups/render_mockups.py */
enum {
    OP_BG = 0, OP_BAND, OP_BAND_HI, OP_BAND_LO,
    OP_LINE, OP_LINE_HI, OP_LINE_LO,
    OP_TEXT, OP_DIM, OP_MUTED,
    OP_GOLD, OP_GOLD_HI, OP_GOLD_LO,
    OP_SEL, OP_SEL_HI, OP_SEL_LO, OP_SELTXT,
    OP_SHADOW,
    OP_RED, OP_RED_HI,
    OP_GREEN, OP_GREEN_HI, OP_GREEN_BG, OP_GREEN_LO,
    OP_BLUE, OP_BLUE_BG,
    OP_PURPLE, OP_CYAN, OP_CYAN_BG,
    OP_ORANGE, OP_PINK, OP_WHITE, OP_YELLOW, OP_GREY,
    OP_CARD, OP_CARD_HI, OP_CARD_LO,
    OP_SUBLINE, OP_SELRED, OP_SELRED_HI,
    OP_MODAL, OP_AMBER_BG,
    OP_COUNT
};

static const uint8_t OP_RGB[OP_COUNT][3] = {
    [OP_BG]        = {0x19, 0x17, 0x15},
    [OP_BAND]      = {0x30, 0x2c, 0x27},
    [OP_BAND_HI]   = {0x41, 0x3b, 0x34},
    [OP_BAND_LO]   = {0x23, 0x20, 0x1c},
    [OP_LINE]      = {0x88, 0x74, 0x5a},
    [OP_LINE_HI]   = {0xb0, 0x99, 0x78},
    [OP_LINE_LO]   = {0x52, 0x45, 0x35},
    [OP_TEXT]      = {0xed, 0xe5, 0xd6},
    [OP_DIM]       = {0xc5, 0xb9, 0xa5},
    [OP_MUTED]     = {0x8c, 0x80, 0x6e},
    [OP_GOLD]      = {0xf5, 0xc1, 0x7e},
    [OP_GOLD_HI]   = {0xff, 0xd9, 0xa0},
    [OP_GOLD_LO]   = {0xb8, 0x83, 0x43},
    [OP_SEL]       = {0x79, 0x54, 0x33},
    [OP_SEL_HI]    = {0x9a, 0x6d, 0x44},
    [OP_SEL_LO]    = {0x57, 0x3a, 0x21},
    [OP_SELTXT]    = {0xff, 0xff, 0xff},
    [OP_SHADOW]    = {0x00, 0x00, 0x00},
    [OP_RED]       = {0xe0, 0x50, 0x50},
    [OP_RED_HI]    = {0xf5, 0x7a, 0x7a},
    [OP_GREEN]     = {0x58, 0xc8, 0x70},
    [OP_GREEN_HI]  = {0x84, 0xe2, 0x98},
    [OP_GREEN_BG]  = {0x1d, 0x45, 0x28},
    [OP_GREEN_LO]  = {0x15, 0x33, 0x1d},
    [OP_BLUE]      = {0x50, 0x90, 0xf0},
    [OP_BLUE_BG]   = {0x1c, 0x2f, 0x4d},
    [OP_PURPLE]    = {0xb0, 0x88, 0xf0},
    [OP_CYAN]      = {0x68, 0xc4, 0xc8},
    [OP_CYAN_BG]   = {0x1a, 0x39, 0x3e},
    [OP_ORANGE]    = {0xf0, 0x90, 0x40},
    [OP_PINK]      = {0xf0, 0x80, 0xc0},
    [OP_WHITE]     = {0xff, 0xff, 0xff},
    [OP_YELLOW]    = {0xff, 0xdc, 0x20},
    [OP_GREY]      = {0xa0, 0xa0, 0xa0},
    [OP_CARD]      = {0x21, 0x1e, 0x1b},
    [OP_CARD_HI]   = {0x28, 0x24, 0x20},
    [OP_CARD_LO]   = {0x1b, 0x18, 0x15},
    [OP_SUBLINE]   = {0x4d, 0x42, 0x35},
    [OP_SELRED]    = {0x63, 0x24, 0x20},
    [OP_SELRED_HI] = {0x80, 0x32, 0x2c},
    [OP_MODAL]     = {0x14, 0x12, 0x10},
    [OP_AMBER_BG]  = {0x46, 0x30, 0x16},
};

static inline uint32_t pack_pixel(bool rgb_mode, int r, int g, int b)
{
    if (rgb_mode)
        return ((uint32_t)(r & 0xff) << 16) | ((uint32_t)(g & 0xff) << 8) | (uint32_t)(b & 0xff);
    int y  = (( 66 * r + 129 * g +  25 * b + 128) >> 8) + 16;
    int cb = ((-38 * r -  74 * g + 112 * b + 128) >> 8) + 128;
    int cr = ((112 * r -  94 * g -  18 * b + 128) >> 8) + 128;
    return ((uint32_t)y << 24) | ((uint32_t)cb << 16) | ((uint32_t)y << 8) | (uint32_t)cr;
}

static inline uint32_t pcol(const online_canvas_t *c, int id)
{
    return pack_pixel(c->rgb_mode, OP_RGB[id][0], OP_RGB[id][1], OP_RGB[id][2]);
}

void online_canvas_reset_bounds(online_canvas_t *c)
{
    c->min_x = ONLINE_W;
    c->min_y = ONLINE_H;
    c->max_x = 0;
    c->max_y = 0;
}

void online_canvas_init(online_canvas_t *c, uint32_t *fb, bool rgb_mode)
{
    c->fb = fb;
    c->rgb_mode = rgb_mode;
    c->rot90 = false;
    c->track_ui = true;
    online_canvas_reset_bounds(c);
}

static inline void rec_ui(online_canvas_t *c, int x, int y)
{
    if (!c->track_ui) return;
    if (x < c->min_x) c->min_x = x;
    if (y < c->min_y) c->min_y = y;
    if (x + 1 > c->max_x) c->max_x = x + 1;
    if (y + 1 > c->max_y) c->max_y = y + 1;
}

static inline void c_put_raw(online_canvas_t *c, int x, int y, uint32_t px)
{
    if (c->rot90) {
        if ((unsigned)x < ONLINE_H && (unsigned)y < ONLINE_W) {
            int px_x = y;
            int px_y = (ONLINE_H - 1) - x;
            c->fb[px_y * ONLINE_W + px_x] = px;
            rec_ui(c, px_x, px_y);
        }
    } else {
        if ((unsigned)x < ONLINE_W && (unsigned)y < ONLINE_H) {
            c->fb[y * ONLINE_W + x] = px;
            rec_ui(c, x, y);
        }
    }
}

static inline void c_put(online_canvas_t *c, int x, int y, int col)
{
    c_put_raw(c, x, y, pcol(c, col));
}

static void c_fill_raw(online_canvas_t *c, int x, int y, int w, int h, uint32_t px)
{
    int cw = c->rot90 ? ONLINE_H : ONLINE_W;
    int ch = c->rot90 ? ONLINE_W : ONLINE_H;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > cw ? cw : x + w;
    int y1 = y + h > ch ? ch : y + h;
    if (x1 <= x0 || y1 <= y0) return;
    if (c->rot90) {
        for (int xx = x0; xx < x1; xx++) {
            int px_y = (ONLINE_H - 1) - xx;
            uint32_t *row = c->fb + px_y * ONLINE_W + y0;
            for (int yy = 0; yy < y1 - y0; yy++) row[yy] = px;
        }
        if (c->track_ui) {
            rec_ui(c, y0, (ONLINE_H - 1) - (x1 - 1));
            rec_ui(c, y1 - 1, (ONLINE_H - 1) - x0);
        }
        return;
    }
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = c->fb + yy * ONLINE_W + x0;
        for (int xx = 0; xx < x1 - x0; xx++) row[xx] = px;
    }
    if (c->track_ui) {
        rec_ui(c, x0, y0);
        rec_ui(c, x1 - 1, y1 - 1);
    }
}

static void c_fill(online_canvas_t *c, int x, int y, int w, int h, int col)
{
    c_fill_raw(c, x, y, w, h, pcol(c, col));
}

static void c_fill_rgb(online_canvas_t *c, int x, int y, int w, int h, int r, int g, int b)
{
    c_fill_raw(c, x, y, w, h, pack_pixel(c->rgb_mode, r, g, b));
}

static void c_vgrad_rgb(online_canvas_t *c, int x, int y, int w, int h,
                        int r0, int g0, int b0, int r1, int g1, int b1)
{
    if (w <= 0 || h <= 0) return;
    int denom = h > 1 ? h - 1 : 1;
    for (int j = 0; j < h; j++) {
        int r = r0 + ((r1 - r0) * j) / denom;
        int g = g0 + ((g1 - g0) * j) / denom;
        int b = b0 + ((b1 - b0) * j) / denom;
        c_fill_raw(c, x, y + j, w, 1, pack_pixel(c->rgb_mode, r, g, b));
    }
}

static void c_vgrad(online_canvas_t *c, int x, int y, int w, int h, int c_top, int c_bot)
{
    c_vgrad_rgb(c, x, y, w, h,
                OP_RGB[c_top][0], OP_RGB[c_top][1], OP_RGB[c_top][2],
                OP_RGB[c_bot][0], OP_RGB[c_bot][1], OP_RGB[c_bot][2]);
}

static inline void c_hline(online_canvas_t *c, int x, int y, int w, int col)
{
    c_fill(c, x, y, w, 1, col);
}

static inline void c_vline(online_canvas_t *c, int x, int y, int h, int col)
{
    c_fill(c, x, y, 1, h, col);
}

/* --------------------- 8x8 and 5x7 Narrow Pixel Fonts ---------------------- */

static const uint8_t NARROW_CAPS[26][5] = {
    {126,9,9,9,126}, {127,73,73,73,54}, {62,65,65,65,34}, {127,65,65,34,28},
    {127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122}, {127,8,8,8,127},
    {0,65,127,65,0}, {32,64,65,63,1}, {127,8,20,34,65}, {127,64,64,64,64},
    {127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62}, {127,9,9,9,6},
    {62,65,81,33,94}, {127,9,25,41,70}, {38,73,73,73,50}, {1,1,127,1,1},
    {63,64,64,64,63}, {31,32,64,32,31}, {127,32,24,32,127}, {99,20,8,20,99},
    {7,8,112,8,7}, {97,81,73,69,67},
};

static const uint8_t NARROW_DIGITS[10][5] = {
    {62,81,73,69,62}, {0,66,127,64,0}, {98,81,73,73,70}, {34,65,73,73,54},
    {24,20,18,127,16}, {39,69,69,69,57}, {62,73,73,73,50}, {1,113,9,5,3},
    {54,73,73,73,54}, {38,73,73,73,62},
};

static void c_glyph8(online_canvas_t *c, int x, int y, unsigned char ch, int col)
{
    if (ch > 127) ch = '?';
    const unsigned char *g = font8x8_basic[ch];
    uint32_t px = pcol(c, col);
    for (int j = 0; j < 8; j++) {
        unsigned char bits = g[j];
        if (!bits) continue;
        for (int i = 0; i < 8; i++)
            if (bits & (1u << i)) c_put_raw(c, x + i, y + j, px);
    }
}

static int c_text8(online_canvas_t *c, int x, int y, const char *s, int col, bool shadow, int max_chars)
{
    int n = 0;
    for (; s && *s && (max_chars < 0 || n < max_chars); s++, n++) {
        unsigned char ch = (unsigned char)toupper((unsigned char)*s);
        if (shadow) c_glyph8(c, x + n * 8 + 1, y + 1, ch, OP_SHADOW);
        c_glyph8(c, x + n * 8, y, ch, col);
    }
    return n * 8;
}

static int c_text8_right(online_canvas_t *c, int xr, int y, const char *s, int col, bool shadow)
{
    int w = (int)strlen(s) * 8;
    c_text8(c, xr - w, y, s, col, shadow, -1);
    return w;
}

static int c_narrow_step(unsigned char ch)
{
    ch = (unsigned char)toupper(ch);
    if (ch == ' ') return 4;
    if (ch == '.' || ch == ',' || ch == ':' || ch == ';' || ch == '!' || ch == '\'' || ch == '`' || ch == 0xb7 || ch == '|') return 3;
    if (ch == '[' || ch == ']' || ch == '"') return 4;
    if (ch == '-' || ch == '=' || ch == '/' || ch == '\\' || ch == '<' || ch == '>' ||
        ch == '(' || ch == ')' || ch == '{' || ch == '}') return 5;
    return 6;
}

static int c_narrow_next_glyph(const char *s, unsigned char *ch_out)
{
    unsigned char ch = (unsigned char)s[0];
    if (ch == 0xc2 && (unsigned char)s[1] == 0xb7) {
        *ch_out = 0xb7;
        return 2;
    }
    if (ch == 0xe2 && (unsigned char)s[1] == 0x80) {
        unsigned char b2 = (unsigned char)s[2];
        if (b2 == 0x93 || b2 == 0x94) { *ch_out = '-';  return 3; }
        if (b2 == 0x98 || b2 == 0x99) { *ch_out = '\''; return 3; }
        if (b2 == 0x9c || b2 == 0x9d) { *ch_out = '"';  return 3; }
        if (b2 == 0xa2)               { *ch_out = 0xb7; return 3; }
    }
    *ch_out = (unsigned char)toupper(ch);
    return 1;
}

static int c_narrow_width(const char *s)
{
    int w = 0;
    while (s && *s) {
        unsigned char ch = 0;
        int n = c_narrow_next_glyph(s, &ch);
        w += c_narrow_step(ch);
        s += n;
    }
    return w > 0 ? w - 1 : 0;
}

static void c_narrow_raw(online_canvas_t *c, int x, int y, const char *s, int col, int max_w)
{
    static const uint8_t g_hash[5]  = {20,62,20,62,20};
    static const uint8_t g_dash[4]  = {8,8,8,8};
    static const uint8_t g_eq[4]    = {20,20,20,20};
    static const uint8_t g_sl[4]    = {64,48,12,3};
    static const uint8_t g_pl[5]    = {8,8,62,8,8};
    static const uint8_t g_amp[5]   = {54,73,85,34,80};
    static const uint8_t g_gt[4]    = {65,34,20,8};
    static const uint8_t g_lt[4]    = {8,20,34,65};
    static const uint8_t g_lp[4]    = {0,28,34,65};
    static const uint8_t g_rp[4]    = {65,34,28,0};
    static const uint8_t g_lb[3]    = {127,65,65};
    static const uint8_t g_rb[3]    = {65,65,127};
    static const uint8_t g_und[5]   = {64,64,64,64,64};
    static const uint8_t g_q[5]     = {2,1,89,9,6};
    static const uint8_t g_pct[5]   = {35,19,8,100,98};
    static const uint8_t g_pipe[1]  = {127};
    static const uint8_t g_at[5]    = {62,65,93,85,30};
    static const uint8_t g_star[5]  = {20,8,62,8,20};
    static const uint8_t g_bsl[4]   = {3,12,48,64};
    static const uint8_t g_dol[5]   = {36,42,127,42,18};
    static const uint8_t g_car[5]   = {4,2,1,2,4};
    static const uint8_t g_til[5]   = {8,4,8,16,8};
    static const uint8_t g_lc[4]    = {8,54,65,65};
    static const uint8_t g_rc[4]    = {65,65,54,8};

    int start_x = x;
    uint32_t px = pcol(c, col);
    while (s && *s) {
        unsigned char ch = 0;
        int n = c_narrow_next_glyph(s, &ch);
        int step = c_narrow_step(ch);
        if (max_w > 0 && (x - start_x) + step > max_w) break;

        const uint8_t *cols = NULL;
        int ncols = 5;
        if (ch >= 'A' && ch <= 'Z') cols = NARROW_CAPS[ch - 'A'];
        else if (ch >= '0' && ch <= '9') cols = NARROW_DIGITS[ch - '0'];
        else if (ch == '#') { cols = g_hash; ncols = 5; }
        else if (ch == '-') { cols = g_dash; ncols = 4; }
        else if (ch == '=') { cols = g_eq; ncols = 4; }
        else if (ch == '/') { cols = g_sl; ncols = 4; }
        else if (ch == '+') { cols = g_pl; ncols = 5; }
        else if (ch == '&') { cols = g_amp; ncols = 5; }
        else if (ch == '>') { cols = g_gt; ncols = 4; }
        else if (ch == '<') { cols = g_lt; ncols = 4; }
        else if (ch == '(') { cols = g_lp; ncols = 4; }
        else if (ch == ')') { cols = g_rp; ncols = 4; }
        else if (ch == '[') { cols = g_lb; ncols = 3; }
        else if (ch == ']') { cols = g_rb; ncols = 3; }
        else if (ch == '_') { cols = g_und; ncols = 5; }
        else if (ch == '?') { cols = g_q; ncols = 5; }
        else if (ch == '%') { cols = g_pct; ncols = 5; }
        else if (ch == '|') { cols = g_pipe; ncols = 1; }
        else if (ch == '@') { cols = g_at; ncols = 5; }
        else if (ch == '*') { cols = g_star; ncols = 5; }
        else if (ch == '\\'){ cols = g_bsl; ncols = 4; }
        else if (ch == '$') { cols = g_dol; ncols = 5; }
        else if (ch == '^') { cols = g_car; ncols = 5; }
        else if (ch == '~') { cols = g_til; ncols = 5; }
        else if (ch == '{') { cols = g_lc; ncols = 4; }
        else if (ch == '}') { cols = g_rc; ncols = 4; }
        else if (ch == '\''){ c_fill_raw(c, x, y, 1, 3, px); }
        else if (ch == '`') { c_put_raw(c, x, y, px); c_put_raw(c, x + 1, y + 1, px); }
        else if (ch == '"') { c_fill_raw(c, x, y, 1, 3, px); c_fill_raw(c, x + 2, y, 1, 3, px); }
        else if (ch == ';') { c_fill_raw(c, x, y + 1, 1, 2, px); c_fill_raw(c, x, y + 4, 2, 2, px); c_put_raw(c, x, y + 6, px); }
        else if (ch == ':') { c_fill_raw(c, x, y + 1, 1, 2, px); c_fill_raw(c, x, y + 4, 1, 2, px); }
        else if (ch == '.') { c_fill_raw(c, x, y + 5, 2, 2, px); }
        else if (ch == ',') { c_fill_raw(c, x, y + 5, 2, 2, px); c_fill_raw(c, x, y + 7, 1, 1, px); }
        else if (ch == '!') { c_fill_raw(c, x, y, 2, 4, px); c_fill_raw(c, x, y + 5, 2, 2, px); }
        else if (ch == 0xb7) { c_fill_raw(c, x, y + 2, 2, 2, px); }

        if (cols) {
            for (int i = 0; i < ncols; i++)
                for (int j = 0; j < 7; j++)
                    if (cols[i] & (1u << j)) c_put_raw(c, x + i, y + j, px);
        }
        x += step;
        s += n;
    }
}

static int c_narrow(online_canvas_t *c, int x, int y, const char *s, int col, bool shadow)
{
    if (shadow) c_narrow_raw(c, x + 1, y + 1, s, OP_SHADOW, 0);
    c_narrow_raw(c, x, y, s, col, 0);
    return c_narrow_width(s);
}

static void c_narrow_clipped(online_canvas_t *c, int x, int y, const char *s, int col, bool shadow, int max_w)
{
    if (shadow) c_narrow_raw(c, x + 1, y + 1, s, OP_SHADOW, max_w);
    c_narrow_raw(c, x, y, s, col, max_w);
}

static int c_narrow_right(online_canvas_t *c, int xr, int y, const char *s, int col, bool shadow)
{
    int w = c_narrow_width(s);
    c_narrow(c, xr - w, y, s, col, shadow);
    return w;
}

static void c_narrow_center(online_canvas_t *c, int x0, int w, int y, const char *s, int col, bool shadow)
{
    int tw = c_narrow_width(s);
    c_narrow(c, x0 + (w - tw) / 2, y, s, col, shadow);
}

/* --------------------- 16-bit Beveled Widgets & Icons ---------------------- */

static void c_bevel_box(online_canvas_t *c, int x, int y, int w, int h,
                        int fill_top, int fill_bot, int border, int hi, int lo,
                        bool shadow, int border_w)
{
    if (shadow) c_fill(c, x + 2, y + 2, w, h, OP_SHADOW);
    c_fill(c, x, y, w, h, border);
    c_hline(c, x, y, w - 1, hi);
    c_vline(c, x, y, h - 1, hi);
    c_hline(c, x + 1, y + h - 1, w - 1, lo);
    c_vline(c, x + w - 1, y + 1, h - 1, lo);
    int iw = w - 2 * border_w, ih = h - 2 * border_w;
    if (iw > 0 && ih > 0)
        c_vgrad(c, x + border_w, y + border_w, iw, ih, fill_top, fill_bot);
}

static void c_recessed_well(online_canvas_t *c, int x, int y, int w, int h)
{
    c_fill(c, x, y, w, h, OP_MODAL);
    c_hline(c, x, y, w, OP_SHADOW);
    c_vline(c, x, y, h, OP_SHADOW);
    c_hline(c, x, y + h - 1, w, OP_SUBLINE);
    c_vline(c, x + w - 1, y, h, OP_SUBLINE);
}

static void c_card_frame(online_canvas_t *c, int x, int y, int w, int h,
                         const char *title, int border, int title_c)
{
    c_vgrad(c, x + 1, y + 1, w - 2, h - 2, OP_CARD_HI, OP_CARD_LO);
    c_hline(c, x + 1, y + 1, w - 2, OP_BAND);
    int bot_c = (border == OP_LINE) ? OP_LINE_LO : border;
    c_hline(c, x, y + h - 1, w, bot_c);
    c_vline(c, x, y, h, border);
    c_vline(c, x + w - 1, y, h, bot_c);
    int tw = c_narrow_width(title);
    int tx = x + (w - tw) / 2;
    if (tx > x + 4) c_hline(c, x, y, tx - x - 4, border);
    int rx = tx + tw + 4;
    if (rx < x + w) c_hline(c, rx, y, (x + w) - rx, border);
    c_narrow(c, tx, y - 3, title, title_c, true);
}

static void c_pill(online_canvas_t *c, int x, int y, int w, int h, int col, int hi, int lo)
{
    c_fill(c, x + 2, y, w - 4, h, col);
    c_fill(c, x + 1, y + 1, w - 2, h - 2, col);
    c_fill(c, x, y + 2, w, h - 4, col);
    c_hline(c, x + 2, y, w - 4, hi);
    c_hline(c, x + 2, y + h - 1, w - 4, lo);
}

static void c_pill_auto(online_canvas_t *c, int x, int y, int w, int h, int col)
{
    int hi = OP_BAND_HI, lo = OP_SHADOW;
    if (col == OP_GOLD) { hi = OP_GOLD_HI; lo = OP_GOLD_LO; }
    else if (col == OP_SEL) { hi = OP_SEL_HI; lo = OP_SEL_LO; }
    else if (col == OP_GREEN) { hi = OP_GREEN_HI; lo = OP_GREEN_BG; }
    else if (col == OP_DIM) { hi = OP_TEXT; lo = OP_LINE_LO; }
    else if (col == OP_RED) { hi = OP_RED_HI; lo = OP_SELRED; }
    c_pill(c, x, y, w, h, col, hi, lo);
}

static void c_micro_badge(online_canvas_t *c, int x, int y, int w, int h,
                          const char *label, int bg, int border, int text_c)
{
    c_fill(c, x + 1, y, w - 2, h, border);
    c_fill(c, x, y + 1, w, h - 2, border);
    c_fill(c, x + 1, y + 1, w - 2, h - 2, bg);
    int r = (OP_RGB[bg][0] * 3 + OP_RGB[border][0]) / 4;
    int g = (OP_RGB[bg][1] * 3 + OP_RGB[border][1]) / 4;
    int b = (OP_RGB[bg][2] * 3 + OP_RGB[border][2]) / 4;
    c_fill_rgb(c, x + 1, y + 1, w - 2, 1, r, g, b);
    c_narrow_center(c, x, w, y + (h - 7) / 2, label, text_c, false);
}

static int c_key_hint(online_canvas_t *c, int x, int y, const char *key, const char *label,
                      int pill_c, int label_c, bool compact)
{
    if (compact) {
        int kw = c_narrow_width(key) + 7;
        if (kw < 13) kw = 13;
        c_pill_auto(c, x, y - 2, kw, 11, pill_c);
        c_narrow_center(c, x, kw, y, key, OP_BG, false);
        int lw = c_narrow(c, x + kw + 3, y, label, label_c, true);
        return kw + 3 + lw;
    } else {
        int klen = (int)strlen(key);
        int kw = klen * 8 + 6;
        if (kw < 14) kw = 14;
        c_pill_auto(c, x, y - 2, kw, 11, pill_c);
        c_text8(c, x + (kw - klen * 8) / 2, y, key, OP_BG, false, -1);
        int lw = c_text8(c, x + kw + 4, y, label, label_c, true, -1);
        return kw + 4 + lw;
    }
}

static void c_draw_crt_logo_mini(online_canvas_t *c, int x, int y)
{
    c_fill(c, x + 6, y,     11, 10, OP_TEXT);
    c_fill(c, x + 5, y + 1, 13,  8, OP_TEXT);
    c_fill(c, x + 7, y + 2,  9,  6, OP_BG);
    c_fill(c, x,     y + 2,  4,  1, OP_GOLD);
    c_fill(c, x + 1, y + 4,  3,  2, OP_ORANGE);
    c_fill(c, x + 2, y + 7,  2,  1, OP_RED);
    c_fill(c, x + 8, y + 2,  7,  1, OP_GOLD);
    c_fill(c, x + 8, y + 4,  7,  2, OP_ORANGE);
    c_fill(c, x + 8, y + 7,  7,  1, OP_RED);
}

static void c_draw_signal_bars(online_canvas_t *c, int x, int y, int bars, int col)
{
    for (int i = 0; i < 3; i++) {
        int bh = 3 + i * 2;
        c_fill(c, x + i * 3, y + (7 - bh), 2, bh, i < bars ? col : OP_SUBLINE);
    }
}

static void c_draw_lock(online_canvas_t *c, int x, int y, int col, int hole_bg)
{
    c_fill(c, x + 2, y,     3, 1, col);
    c_fill(c, x + 1, y + 1, 1, 2, col);
    c_fill(c, x + 5, y + 1, 1, 2, col);
    c_fill(c, x,     y + 3, 7, 5, col);
    c_fill(c, x + 3, y + 4, 1, 3, hole_bg);
}

static void c_draw_check(online_canvas_t *c, int x, int y, int col)
{
    static const int8_t pts[16][2] = {
        {0,4},{1,5},{2,6},{3,5},{4,4},{5,3},{6,2},{7,1},
        {0,3},{1,4},{2,5},{3,4},{4,3},{5,2},{6,1},{7,0}
    };
    for (int i = 0; i < 16; i++) c_put(c, x + pts[i][0], y + pts[i][1], col);
}

static void c_draw_tri_left(online_canvas_t *c, int x, int y, int col)
{
    c_fill(c, x + 2, y,     1, 5, col);
    c_fill(c, x + 1, y + 1, 1, 3, col);
    c_fill(c, x,     y + 2, 1, 1, col);
}

static void c_draw_tri_right(online_canvas_t *c, int x, int y, int col)
{
    c_fill(c, x,     y,     1, 5, col);
    c_fill(c, x + 1, y + 1, 1, 3, col);
    c_fill(c, x + 2, y + 2, 1, 1, col);
}

static void c_header_band(online_canvas_t *c)
{
    int cw = c->rot90 ? ONLINE_TATE_W : ONLINE_W;
    int ch = c->rot90 ? ONLINE_TATE_H : ONLINE_H;
    int sx0 = c->rot90 ? ONLINE_TATE_SAFE_X0 : ONLINE_SAFE_X0;
    int sx1 = c->rot90 ? ONLINE_TATE_SAFE_X1 : ONLINE_SAFE_X1;
    c->track_ui = false;
    c_fill(c, 0, 0, cw, ch, OP_BG);
    c_vgrad(c, 0, 16, cw, 14, OP_BAND_HI, OP_BAND_LO);
    c->track_ui = true;
    c_hline(c, sx0, 16, sx1 - sx0, OP_BAND_HI);
    c_hline(c, sx0, 30, sx1 - sx0, OP_LINE);
}

static void c_footer_band(online_canvas_t *c)
{
    int cw = c->rot90 ? ONLINE_TATE_W : ONLINE_W;
    int sx0 = c->rot90 ? ONLINE_TATE_SAFE_X0 : ONLINE_SAFE_X0;
    int sx1 = c->rot90 ? ONLINE_TATE_SAFE_X1 : ONLINE_SAFE_X1;
    int fy0 = c->rot90 ? 289 : 209;
    c->track_ui = false;
    c_vgrad(c, 0, fy0, cw, 15, OP_BAND, OP_BAND_LO);
    c->track_ui = true;
    c_hline(c, sx0, fy0, sx1 - sx0, OP_LINE);
}

static void c_draw_nes_cart(online_canvas_t *c, int x, int y)
{
    c_fill(c, x + 2, y + 2, 26, 30, OP_SHADOW);
    c_fill_rgb(c, x, y, 26, 30, 0x8c, 0x89, 0x84);
    c_fill_rgb(c, x, y, 25, 1, 0xb6, 0xb2, 0xac);
    c_fill_rgb(c, x, y, 1, 29, 0xb6, 0xb2, 0xac);
    c_fill_rgb(c, x + 1, y + 29, 25, 1, 0x4e, 0x4b, 0x47);
    c_fill_rgb(c, x + 25, y + 1, 1, 29, 0x4e, 0x4b, 0x47);
    c_fill_rgb(c, x + 2, y + 1, 5, 22, 0x62, 0x5f, 0x5a);
    for (int ry = y + 2; ry < y + 22; ry += 2)
        c_fill_rgb(c, x + 2, ry, 5, 1, 0x9c, 0x99, 0x94);
    c_fill_rgb(c, x + 3, y + 24, 20, 5, 0x5a, 0x57, 0x52);
    c_fill_rgb(c, x + 5, y + 26, 16, 2, 0x38, 0x35, 0x32);
    c_fill_rgb(c, x + 9, y + 2, 14, 19, 0x20, 0x18, 0x16);
    c_hline(c, x + 9, y + 2, 14, OP_RED);
    c_hline(c, x + 9, y + 3, 14, OP_RED);
    c_fill_rgb(c, x + 10, y + 5, 12, 5, 0x9e, 0x2c, 0x24);
    c_fill(c, x + 11, y + 6, 10, 2, OP_GOLD);
    c_fill(c, x + 10, y + 12, 12, 2, OP_ORANGE);
    c_fill(c, x + 11, y + 15, 10, 2, OP_TEXT);
    c_fill_rgb(c, x + 10, y + 18, 12, 2, 0x45, 0x38, 0x30);
}

static void c_draw_snes_cart(online_canvas_t *c, int x, int y)
{
    c_fill(c, x + 2, y + 2, 26, 28, OP_SHADOW);
    /* NA SNES grey shell with top ridge & bottom connector recess */
    c_fill_rgb(c, x, y + 2, 26, 26, 0x98, 0x96, 0xa2);
    c_fill_rgb(c, x + 2, y, 22, 2, 0xb8, 0xb6, 0xc4);
    c_fill_rgb(c, x, y + 2, 25, 1, 0xc6, 0xc4, 0xd2);
    c_fill_rgb(c, x, y + 2, 1, 25, 0xc6, 0xc4, 0xd2);
    c_fill_rgb(c, x + 1, y + 27, 25, 1, 0x4c, 0x4a, 0x56);
    c_fill_rgb(c, x + 25, y + 2, 1, 26, 0x4c, 0x4a, 0x56);
    /* Side grip channels */
    c_fill_rgb(c, x + 2, y + 4, 2, 18, 0x6c, 0x68, 0x7c);
    c_fill_rgb(c, x + 22, y + 4, 2, 18, 0x6c, 0x68, 0x7c);
    /* Bottom edge connector */
    c_fill_rgb(c, x + 4, y + 23, 18, 4, 0x52, 0x4e, 0x60);
    c_fill_rgb(c, x + 6, y + 25, 14, 2, 0x34, 0x31, 0x3e);
    /* 16-bit cartridge label with SNES purple header */
    c_fill_rgb(c, x + 5, y + 4, 16, 17, 0x1c, 0x18, 0x26);
    c_fill(c, x + 5, y + 4, 16, 3, OP_PURPLE);
    c_fill(c, x + 6, y + 8, 14, 2, OP_GOLD);
    c_fill(c, x + 6, y + 11, 14, 2, OP_CYAN);
    c_fill(c, x + 7, y + 14, 12, 2, OP_TEXT);
    c_fill(c, x + 6, y + 17, 14, 2, OP_RED);
}

static void c_draw_genesis_cart(online_canvas_t *c, int x, int y)
{
    c_fill(c, x + 2, y + 2, 26, 28, OP_SHADOW);
    /* Matte black Sega Genesis / Mega Drive cartridge shell with rounded top */
    c_fill_rgb(c, x + 2, y, 22, 2, 0x3a, 0x3c, 0x44);
    c_fill_rgb(c, x, y + 2, 26, 26, 0x24, 0x26, 0x2c);
    c_fill_rgb(c, x + 1, y + 2, 24, 1, 0x48, 0x4c, 0x56);
    c_fill_rgb(c, x, y + 2, 1, 25, 0x42, 0x46, 0x50);
    c_fill_rgb(c, x + 1, y + 27, 25, 1, 0x10, 0x11, 0x14);
    c_fill_rgb(c, x + 25, y + 2, 1, 26, 0x10, 0x11, 0x14);
    /* Iconic side lock notch */
    c_fill_rgb(c, x + 23, y + 13, 3, 5, 0x14, 0x14, 0x18);
    /* Bottom edge connector */
    c_fill_rgb(c, x + 4, y + 23, 18, 4, 0x18, 0x19, 0x1e);
    c_fill_rgb(c, x + 6, y + 25, 14, 2, 0x0c, 0x0d, 0x10);
    /* 16-bit Genesis cartridge artwork with Sega Blue header & gold/red stripes */
    c_fill_rgb(c, x + 4, y + 4, 18, 17, 0x12, 0x16, 0x22);
    c_fill(c, x + 4, y + 4, 18, 4, OP_BLUE);
    c_fill(c, x + 6, y + 5, 14, 2, OP_WHITE);
    c_fill(c, x + 5, y + 10, 16, 2, OP_GOLD);
    c_fill(c, x + 6, y + 13, 14, 2, OP_RED);
    c_fill(c, x + 5, y + 16, 16, 2, OP_CYAN);
}

static void c_draw_arcade_cab(online_canvas_t *c, int x, int y, bool tate)
{
    c_fill(c, x + 2, y + 2, 26, 28, OP_SHADOW);
    /* Classic Japanese candy / woodgrain arcade cabinet silhouette */
    c_fill_rgb(c, x + 2, y, 22, 28, 0x2c, 0x28, 0x26);
    c_fill_rgb(c, x, y + 2, 26, 26, 0x24, 0x20, 0x1e);
    c_fill_rgb(c, x + 2, y, 22, 1, 0x58, 0x50, 0x48);
    c_fill_rgb(c, x, y + 2, 1, 25, 0x4e, 0x46, 0x3e);
    c_fill_rgb(c, x + 1, y + 27, 25, 1, 0x10, 0x0e, 0x0c);
    c_fill_rgb(c, x + 25, y + 2, 1, 26, 0x10, 0x0e, 0x0c);
    /* Illuminated marquee bar */
    c_fill(c, x + 3, y + 2, 20, 4, tate ? OP_CYAN : OP_ORANGE);
    c_fill(c, x + 5, y + 3, 16, 2, OP_GOLD_HI);
    /* Recessed CRT bezel (4:3 horizontal vs 3:4 vertical TATE monitor) */
    c_fill_rgb(c, x + 3, y + 7, 20, 13, 0x10, 0x11, 0x16);
    if (tate) {
        c_fill_rgb(c, x + 8, y + 8, 10, 11, 0x14, 0x2c, 0x36);
        c_fill(c, x + 9, y + 9, 8, 1, OP_CYAN);
        c_fill(c, x + 12, y + 11, 2, 2, OP_GOLD_HI);
        c_fill(c, x + 11, y + 15, 4, 2, OP_RED);
    } else {
        c_fill_rgb(c, x + 5, y + 9, 16, 9, 0x28, 0x1a, 0x14);
        c_fill(c, x + 6, y + 10, 14, 1, OP_ORANGE);
        c_fill(c, x + 7, y + 12, 5, 2, OP_GOLD);
        c_fill(c, x + 14, y + 13, 5, 2, OP_CYAN);
        c_fill(c, x + 6, y + 16, 14, 1, OP_RED);
    }
    /* Control panel deck with ball-top joystick & 6-button cluster */
    c_fill_rgb(c, x + 2, y + 21, 22, 4, 0x3c, 0x36, 0x32);
    c_fill(c, x + 6, y + 21, 2, 2, OP_RED_HI);
    c_put(c, x + 12, y + 22, OP_GOLD);
    c_put(c, x + 14, y + 22, OP_GREEN);
    c_put(c, x + 16, y + 22, OP_BLUE);
    c_put(c, x + 12, y + 24, OP_RED);
    c_put(c, x + 14, y + 24, OP_ORANGE);
    c_put(c, x + 16, y + 24, OP_CYAN);
    /* Coin door */
    c_fill_rgb(c, x + 9, y + 25, 8, 2, 0x16, 0x14, 0x12);
    c_put(c, x + 11, y + 25, OP_RED);
    c_put(c, x + 14, y + 25, OP_RED);
}

static int color_accent(int color_idx)
{
    static const int map[ONLINE_COLOR_COUNT] = {
        OP_GOLD, OP_GREEN, OP_BLUE, OP_RED, OP_PURPLE, OP_CYAN, OP_ORANGE, OP_PINK
    };
    if (color_idx < 0 || color_idx >= ONLINE_COLOR_COUNT) return OP_GOLD;
    return map[color_idx];
}

static int color_bg(int color_idx)
{
    static const int map[ONLINE_COLOR_COUNT] = {
        OP_SEL, OP_GREEN_BG, OP_BLUE_BG, OP_SELRED, OP_BAND, OP_CYAN_BG, OP_AMBER_BG, OP_SELRED
    };
    if (color_idx < 0 || color_idx >= ONLINE_COLOR_COUNT) return OP_SEL;
    return map[color_idx];
}

static void c_draw_avatar(online_canvas_t *c, int x, int y, int size, int color_idx, int icon_idx)
{
    int acc = color_accent(color_idx);
    int bg  = color_bg(color_idx);
    c_bevel_box(c, x, y, size, size, bg, OP_MODAL, acc,
                acc == OP_GOLD ? OP_WHITE : acc, OP_SHADOW, false, 1);
    int cx = x + size / 2, cy = y + size / 2;
    switch (icon_idx) {
    case ONLINE_ICON_PAD:
        c_fill(c, cx - 6, cy - 3, 12, 6, OP_TEXT);
        c_fill(c, cx - 5, cy - 2, 10, 4, OP_BAND);
        c_fill(c, cx - 4, cy - 1, 3, 1, OP_TEXT);
        c_fill(c, cx - 3, cy - 2, 1, 3, OP_TEXT);
        c_fill(c, cx + 1, cy,     2, 2, OP_RED);
        c_fill(c, cx + 4, cy,     2, 2, OP_RED);
        break;
    case ONLINE_ICON_CART:
        c_fill(c, cx - 4, cy - 5, 8, 10, OP_DIM);
        c_fill(c, cx - 2, cy - 4, 5, 6, OP_RED);
        c_fill(c, cx - 1, cy - 3, 3, 2, OP_GOLD);
        c_fill(c, cx - 3, cy + 3, 6, 2, OP_BAND);
        break;
    case ONLINE_ICON_STAR:
        c_fill(c, cx - 1, cy - 5, 2, 10, OP_GOLD_HI);
        c_fill(c, cx - 5, cy - 1, 10, 2, OP_GOLD_HI);
        c_fill(c, cx - 3, cy - 3, 6, 6, OP_GOLD);
        break;
    case ONLINE_ICON_BOLT:
        c_fill(c, cx,     cy - 5, 3, 3, OP_YELLOW);
        c_fill(c, cx - 2, cy - 2, 5, 2, OP_YELLOW);
        c_fill(c, cx - 1, cy,     5, 2, OP_GOLD);
        c_fill(c, cx - 3, cy + 2, 3, 3, OP_ORANGE);
        break;
    case ONLINE_ICON_CROWN:
        c_fill(c, cx - 5, cy + 1, 10, 3, OP_GOLD);
        c_fill(c, cx - 5, cy - 3, 2, 4, OP_GOLD_HI);
        c_fill(c, cx - 1, cy - 4, 2, 5, OP_GOLD_HI);
        c_fill(c, cx + 3, cy - 3, 2, 4, OP_GOLD_HI);
        c_put(c, cx - 4, cy + 2, OP_RED);
        c_put(c, cx,     cy + 2, OP_CYAN);
        c_put(c, cx + 4, cy + 2, OP_RED);
        break;
    case ONLINE_ICON_CRT:
    default:
        c_fill(c, cx - 5, cy - 4, 10, 8, OP_TEXT);
        c_fill(c, cx - 4, cy - 3,  8, 6, OP_BG);
        c_fill(c, cx - 3, cy - 2,  6, 1, OP_GOLD);
        c_fill(c, cx - 3, cy,      6, 1, OP_ORANGE);
        c_fill(c, cx - 3, cy + 2,  6, 1, OP_RED);
        c_fill(c, cx - 3, cy + 4,  6, 1, OP_DIM);
        break;
    }
}

static void c_dim_backdrop(online_canvas_t *c)
{
    for (int i = 0; i < ONLINE_W * ONLINE_H; i++) {
        uint32_t p = c->fb[i];
        if (c->rgb_mode) {
            int r = ((p >> 16) & 0xff) / 3;
            int g = ((p >> 8) & 0xff) / 3;
            int b = (p & 0xff) / 3;
            c->fb[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        } else {
            int y0 = (int)((p >> 24) & 0xffu);
            int cb = (int)((p >> 16) & 0xffu);
            int y1 = (int)((p >> 8) & 0xffu);
            int cr = (int)(p & 0xffu);
            y0 = y0 > 16 ? 16 + ((y0 - 16) * 5) / 16 : 16;
            y1 = y1 > 16 ? 16 + ((y1 - 16) * 5) / 16 : 16;
            cb = 128 + ((cb - 128) >> 1);
            cr = 128 + ((cr - 128) >> 1);
            c->fb[i] = ((uint32_t)y0 << 24) | ((uint32_t)cb << 16) | ((uint32_t)y1 << 8) | (uint32_t)cr;
        }
    }
}

static int ping_bars(int ms)
{
    if (ms <= 0) return 3;
    if (ms <= 45) return 3;
    if (ms <= 85) return 2;
    return 1;
}

static int ping_color(int ms)
{
    if (ms <= 30) return OP_GREEN_HI;
    if (ms <= 45) return OP_GREEN;
    if (ms <= 85) return OP_GOLD;
    return OP_RED_HI;
}

/* --------------------- Screen 1: Online Lobbies Browser -------------------- */

static void draw_header_tabs(const online_ui_t *ui, online_canvas_t *c)
{
    c_header_band(c);
    c_draw_crt_logo_mini(c, 16, 18);

    char chat_lbl[16];
    bool show_unread = (ui->chat_unread > 0 && ui->tab != ONLINE_TAB_CHAT);
    if (show_unread) {
        if (ui->chat_unread > 9) strcpy(chat_lbl, "CHAT(9+)");
        else snprintf(chat_lbl, sizeof chat_lbl, "CHAT(%d)", ui->chat_unread);
    } else {
        strcpy(chat_lbl, "CHAT");
    }

    if (c->rot90) {
        /* 240x320 TATE portrait header strictly inside x:16..224, y:16..30 */
        if (ui->tab == ONLINE_TAB_ROOMS) {
            c_pill(c, 35, 17, 38, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
            c_narrow_center(c, 35, 38, 19, "ROOMS", OP_SELTXT, true);
        } else {
            c_narrow_center(c, 35, 38, 19, "ROOMS", OP_DIM, true);
        }
        c_vline(c, 74, 19, 7, OP_SUBLINE);

        if (ui->tab == ONLINE_TAB_CHAT) {
            c_pill(c, 76, 17, 48, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
            c_narrow_center(c, 76, 48, 19, "CHAT", OP_SELTXT, true);
        } else {
            c_narrow_center(c, 76, 48, 19, chat_lbl, show_unread ? OP_GOLD_HI : OP_DIM, true);
        }
        c_vline(c, 125, 19, 7, OP_SUBLINE);

        if (ui->tab == ONLINE_TAB_ONLINE || ui->tab == ONLINE_TAB_FRIENDS) {
            c_pill(c, 127, 17, 42, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
            c_narrow_center(c, 127, 42, 19,
                            ui->tab == ONLINE_TAB_FRIENDS ? "FRNDS" : "ONLINE",
                            OP_SELTXT, true);
        } else {
            c_narrow_center(c, 127, 42, 19, "ONLINE", OP_DIM, true);
        }

        c_fill(c, 174, 21, 3, 3, ui->authenticated ? OP_GREEN : OP_GOLD);
        c_micro_badge(c, 180, 17, 44, 11, "TATE", OP_CYAN_BG, OP_CYAN, OP_WHITE);
        return;
    }

    if (ui->tab == ONLINE_TAB_ROOMS) {
        c_pill(c, 36, 17, 42, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
        c_narrow_center(c, 36, 42, 19, "ROOMS", OP_SELTXT, true);
    } else {
        c_narrow_center(c, 36, 42, 19, "ROOMS", OP_DIM, true);
    }
    c_vline(c, 80, 19, 7, OP_SUBLINE);

    if (ui->tab == ONLINE_TAB_CHAT) {
        c_pill(c, 83, 17, 50, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
        c_narrow_center(c, 83, 50, 19, "CHAT", OP_SELTXT, true);
    } else if (show_unread) {
        c_micro_badge(c, 83, 17, 50, 11, chat_lbl, OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);
    } else {
        c_narrow_center(c, 83, 50, 19, "CHAT", OP_DIM, true);
    }
    c_vline(c, 135, 19, 7, OP_SUBLINE);

    if (ui->tab == ONLINE_TAB_ONLINE || ui->tab == ONLINE_TAB_FRIENDS) {
        c_pill(c, 138, 17, 44, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
        c_narrow_center(c, 138, 44, 19,
                        ui->tab == ONLINE_TAB_FRIENDS ? "FRNDS" : "ONLINE",
                        OP_SELTXT, true);
    } else {
        c_narrow_center(c, 138, 44, 19, "ONLINE", OP_DIM, true);
    }

    const char *reg = online_region_code(ui->profile.region);
    const char *who = ui->profile.tag[0] ? ui->profile.tag : ui->profile.handle;
    char badge[40];
    snprintf(badge, sizeof badge, "%s \xc2\xb7 %s", who, reg);
    int bw = c_narrow_width(badge);
    int bx = ONLINE_SAFE_X1 - 1 - bw;
    if (bx < 194) bx = 194;
    c_fill(c, bx - 6, 21, 3, 3, ui->authenticated ? OP_GREEN : OP_GOLD);
    int w1 = c_narrow_width(who);
    c_narrow_clipped(c, bx, 19, who, OP_GOLD, true, ONLINE_SAFE_X1 - bx - 30);
    if (bx + w1 + 26 <= ONLINE_SAFE_X1) {
        c_narrow(c, bx + w1 + 2, 19, "\xc2\xb7", OP_LINE, false);
        c_narrow(c, bx + w1 + 7, 19, reg, OP_GREEN_HI, true);
    }
}

static void draw_footer_keys(online_canvas_t *c, const char *const *keys,
                             const char *const *labels,
                             const int *pill_cols, const int *label_cols, int n)
{
    c_footer_band(c);
    int widths[4];
    int total_w = 0;
    if (c->rot90) {
        /* 240x320 TATE portrait footer: compact 5x7 hints inside x:16..224, y:289..304 */
        for (int i = 0; i < n; i++) {
            int kw = c_narrow_width(keys[i]) + 7;
            if (kw < 13) kw = 13;
            widths[i] = kw + 3 + c_narrow_width(labels[i]);
            total_w += widths[i];
        }
        int avail = ONLINE_TATE_SAFE_X1 - ONLINE_TATE_SAFE_X0; /* 208px */
        int fx, spacing;
        if (n == 3) {
            spacing = (avail - total_w) / 4;
            if (spacing > 22) spacing = 22;
            if (spacing < 4) spacing = 4;
            int span = total_w + spacing * 2;
            fx = ONLINE_TATE_SAFE_X0 + (avail - span) / 2;
        } else {
            spacing = (n > 1) ? (avail - total_w) / (n - 1) : 0;
            if (spacing < 3) spacing = 3;
            fx = ONLINE_TATE_SAFE_X0;
        }
        for (int i = 0; i < n; i++) {
            c_key_hint(c, fx, 293, keys[i], labels[i], pill_cols[i], label_cols[i], true);
            fx += widths[i] + spacing;
        }
        return;
    }
    for (int i = 0; i < n; i++) {
        int kw = (int)strlen(keys[i]) * 8 + 6;
        if (kw < 14) kw = 14;
        widths[i] = kw + 4 + (int)strlen(labels[i]) * 8;
        total_w += widths[i];
    }
    int fx, spacing;
    if (n == 3) {
        spacing = 28;
        int span = total_w + spacing * 2;
        fx = 16 + (288 - span) / 2;
    } else {
        spacing = (n > 1) ? (287 - total_w) / (n - 1) : 0;
        if (spacing < 4) spacing = 4;
        fx = 16;
    }
    for (int i = 0; i < n; i++) {
        c_key_hint(c, fx, 213, keys[i], labels[i], pill_cols[i], label_cols[i], false);
        fx += widths[i] + spacing;
    }
}

static bool room_is_tate(const online_room_summary_t *r)
{
    return r && (!strcasecmp(r->system, "tate") || !strcasecmp(r->orientation, "tate"));
}

static bool room_detail_is_tate(const online_room_detail_t *r)
{
    return r && (!strcasecmp(r->system, "tate") || !strcasecmp(r->orientation, "tate"));
}

typedef enum {
    TATE_BADGE_CPS1 = 0,
    TATE_BADGE_CPS2 = 1,
    TATE_BADGE_FBA  = 2,
    TATE_BADGE_MAME = 3,
} tate_core_badge_t;

static tate_core_badge_t tate_core_from_engine(const char *engine)
{
    if (!engine || !*engine) return TATE_BADGE_FBA;
    if (!strcasecmp(engine, "fbalpha2012_cps1")) return TATE_BADGE_CPS1;
    if (!strcasecmp(engine, "fbalpha2012_cps2")) return TATE_BADGE_CPS2;
    if (!strcasecmp(engine, "mame2003_plus"))    return TATE_BADGE_MAME;
    return TATE_BADGE_FBA;
}

static const char *tate_core_badge_label(tate_core_badge_t f)
{
    if (f == TATE_BADGE_CPS1) return "CPS1";
    if (f == TATE_BADGE_CPS2) return "CPS2";
    if (f == TATE_BADGE_MAME) return "MAME";
    return "FBA";
}

const char *online_ui_sys_pill_label(online_sys_filter_t f)
{
    if (f == ONLINE_SYS_NES)     return "NES";
    if (f == ONLINE_SYS_SNES)    return "SNES";
    if (f == ONLINE_SYS_GENESIS) return "GEN";
    if (f == ONLINE_SYS_ARCADE)  return "ARC";
    if (f == ONLINE_SYS_TATE)    return "TATE";
    return "ALL";
}

bool online_ui_is_rot90(const online_ui_t *ui)
{
    if (!ui) return false;
    if (ui->screen == ONLINE_SCR_WAITING) {
        if (ui->active_room.system[0] || ui->active_room.orientation[0])
            return room_detail_is_tate(&ui->active_room);
        return ui->sys_filter == ONLINE_SYS_TATE || ui->tate_ui;
    }
    if (ui->screen == ONLINE_SCR_PAUSE)
        return ui->tate_ui;
    if (ui->popup == ONLINE_POPUP_HOST) {
        if (ui->host_rom_locked)
            return ui->host_locked_rom.core == ARCADE_TATE;
        if (ui->sys_filter == ONLINE_SYS_TATE) return true;
        if (ui->roms.count > 0 && ui->host_rom_idx >= 0 && ui->host_rom_idx < ui->roms.count &&
            ui->roms.items[ui->host_rom_idx].core == ARCADE_TATE)
            return true;
        return false;
    }
    return ui->sys_filter == ONLINE_SYS_TATE;
}

static enum core core_from_system_str(const char *system)
{
    if (system && !strcasecmp(system, "snes")) return SNES;
    if (system && !strcasecmp(system, "genesis")) return GENESIS;
    if (system && !strcasecmp(system, "arcade")) return ARCADE;
    if (system && !strcasecmp(system, "tate")) return ARCADE_TATE;
    return NES;
}

static const online_patch_index_t *patches_for_core(const online_ui_t *ui, enum core core)
{
    if (core == SNES) return &ui->snes_patches;
    if (core == GENESIS) return &ui->genesis_patches;
    return &ui->patches;
}

static const online_patch_index_t *patches_for_system(const online_ui_t *ui, const char *system)
{
    return patches_for_core(ui, core_from_system_str(system));
}

static bool rom_matches_orientation(const online_ui_t *ui, const online_rom_entry_t *r)
{
    if (!r) return false;
    bool want_tate = (ui->sys_filter == ONLINE_SYS_TATE || ui->tate_ui);
    return want_tate ? (r->core == ARCADE_TATE) : (r->core != ARCADE_TATE);
}

static int find_first_oriented_rom(const online_ui_t *ui)
{
    for (int i = 0; i < ui->roms.count; i++) {
        if (rom_matches_orientation(ui, &ui->roms.items[i])) return i;
    }
    return -1;
}

static int find_next_oriented_rom(const online_ui_t *ui, int cur, int dir)
{
    if (ui->roms.count <= 0) return -1;
    if (cur < 0 || cur >= ui->roms.count) return find_first_oriented_rom(ui);
    for (int step = 1; step <= ui->roms.count; step++) {
        int idx = (cur + step * dir + ui->roms.count * 2) % ui->roms.count;
        if (rom_matches_orientation(ui, &ui->roms.items[idx])) return idx;
    }
    return rom_matches_orientation(ui, &ui->roms.items[cur]) ? cur : -1;
}

static int find_first_rom_for_sys_filter(const online_ui_t *ui)
{
    if (!ui || ui->roms.count <= 0) return -1;
    bool want_exact = true;
    enum core want = NES;
    if (ui->sys_filter == ONLINE_SYS_NES) want = NES;
    else if (ui->sys_filter == ONLINE_SYS_SNES) want = SNES;
    else if (ui->sys_filter == ONLINE_SYS_GENESIS) want = GENESIS;
    else if (ui->sys_filter == ONLINE_SYS_ARCADE) want = ARCADE;
    else if (ui->sys_filter == ONLINE_SYS_TATE) want = ARCADE_TATE;
    else want_exact = false;

    if (want_exact) {
        for (int i = 0; i < ui->roms.count; i++) {
            if (ui->roms.items[i].core == want) return i;
        }
    }
    if (ui->host_rom_idx >= 0 && ui->host_rom_idx < ui->roms.count &&
        rom_matches_orientation(ui, &ui->roms.items[ui->host_rom_idx])) {
        return ui->host_rom_idx;
    }
    return find_first_oriented_rom(ui);
}

static online_rom_entry_t *host_selected_rom_mut(online_ui_t *ui)
{
    if (!ui) return NULL;
    if (ui->host_rom_locked) {
        return ui->host_locked_rom.path[0] ? &ui->host_locked_rom : NULL;
    }
    if (ui->roms.count > 0 && ui->host_rom_idx >= 0 && ui->host_rom_idx < ui->roms.count &&
        rom_matches_orientation(ui, &ui->roms.items[ui->host_rom_idx])) {
        return &ui->roms.items[ui->host_rom_idx];
    }
    int first = find_first_oriented_rom(ui);
    return (first >= 0) ? &ui->roms.items[first] : NULL;
}

static const online_rom_entry_t *host_selected_rom(const online_ui_t *ui)
{
    if (!ui) return NULL;
    if (ui->host_rom_locked) {
        return ui->host_locked_rom.path[0] ? &ui->host_locked_rom : NULL;
    }
    if (ui->roms.count > 0 && ui->host_rom_idx >= 0 && ui->host_rom_idx < ui->roms.count &&
        rom_matches_orientation(ui, &ui->roms.items[ui->host_rom_idx])) {
        return &ui->roms.items[ui->host_rom_idx];
    }
    int first = find_first_oriented_rom(ui);
    return (first >= 0) ? &ui->roms.items[first] : NULL;
}

const online_rom_entry_t *online_ui_host_active_rom(const online_ui_t *ui)
{
    return host_selected_rom(ui);
}

int online_ui_host_visible_rows(const online_ui_t *ui, int out_rows[6])
{
    int n = 0;
    if (!ui || !out_rows) return 0;
    const online_rom_entry_t *rom = host_selected_rom(ui);
    enum core rcore = rom ? rom->core : (ui->tate_ui ? ARCADE_TATE : NES);
    bool rom_has_patches = (rcore != ARCADE && rcore != ARCADE_TATE);
    const online_patch_index_t *pidx = patches_for_core(ui, rcore);

    if (!ui->host_rom_locked) {
        out_rows[n++] = 0; /* ROM selector */
        out_rows[n++] = 1; /* Patch selector */
    } else if (!ui->host_patch_locked && rom_has_patches && pidx->count > 0) {
        out_rows[n++] = 1; /* Optional patch toggle when classic + available SD patches */
    }
    out_rows[n++] = 2; /* Visibility */
    out_rows[n++] = 3; /* Netplay mode */
    out_rows[n++] = 4; /* Input delay */
    out_rows[n++] = 5; /* Create room */
    return n;
}

static enum core host_selected_core(const online_ui_t *ui)
{
    const online_rom_entry_t *rom = host_selected_rom(ui);
    if (rom) return rom->core;
    return (ui->sys_filter == ONLINE_SYS_TATE || ui->tate_ui) ? ARCADE_TATE : NES;
}

int online_ui_build_dynamic_pills(const online_ui_t *ui, int out_filters[ONLINE_SYS_COUNT])
{
    int n = 0;
    if (!ui || !out_filters) return 0;

    /* ONE unified Online Lobby tab bar: ALL (always shown) + ONLY live systems
     * with >= 1 live room: NES, SNES, GEN, ARC, TATE. */
    out_filters[n++] = ONLINE_SYS_ALL;
    bool has_sys[ONLINE_SYS_COUNT] = {0};
    for (int i = 0; i < ui->room_count; i++) {
        const online_room_summary_t *r = &ui->rooms[i];
        if (room_is_tate(r))
            has_sys[ONLINE_SYS_TATE] = true;
        else if (!strcasecmp(r->system, "nes") || !strcasecmp(r->system, "fds"))
            has_sys[ONLINE_SYS_NES] = true;
        else if (!strcasecmp(r->system, "snes"))
            has_sys[ONLINE_SYS_SNES] = true;
        else if (!strcasecmp(r->system, "genesis"))
            has_sys[ONLINE_SYS_GENESIS] = true;
        else if (!strcasecmp(r->system, "arcade"))
            has_sys[ONLINE_SYS_ARCADE] = true;
    }
    /* When opened directly from Scanline's TATE menu / game action popup, keep [TATE]
     * selected & rotated even if 0 TATE rooms are live until the player switches tabs. */
    if (ui->entered_from_tate && ui->sys_filter == ONLINE_SYS_TATE)
        has_sys[ONLINE_SYS_TATE] = true;

    static const online_sys_filter_t sys_order[5] = {
        ONLINE_SYS_NES, ONLINE_SYS_SNES, ONLINE_SYS_GENESIS, ONLINE_SYS_ARCADE, ONLINE_SYS_TATE
    };
    for (int i = 0; i < 5; i++) {
        if (has_sys[sys_order[i]]) out_filters[n++] = sys_order[i];
    }
    return n;
}

static bool pill_list_contains(const int *pills, int count, int value)
{
    for (int i = 0; i < count; i++) {
        if (pills[i] == value) return true;
    }
    return false;
}

bool online_ui_reconcile_filters(online_ui_t *ui)
{
    if (!ui) return false;
    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);
    if (ui->sys_filter != ONLINE_SYS_ALL &&
        !pill_list_contains(pills, npills, (int)ui->sys_filter)) {
        ui->sys_filter = ONLINE_SYS_ALL;
        ui->entered_from_tate = false;
        ui->tate_ui = online_ui_is_rot90(ui);
        ui->room_sel = ui->room_top = 0;
        return true;
    }
    ui->tate_ui = online_ui_is_rot90(ui);
    return false;
}

static bool room_passes_filter_ui(const online_ui_t *ui, const online_room_summary_t *r,
                                  int effective_filter)
{
    if (effective_filter == ONLINE_SYS_TATE) {
        return room_is_tate(r);
    }
    /* Horizontal tabs (ALL, NES, SNES, GEN, ARC) strictly show horizontal rooms only */
    if (room_is_tate(r)) return false;
    if (effective_filter == ONLINE_SYS_NES &&
        strcasecmp(r->system, "nes") != 0 && strcasecmp(r->system, "fds") != 0)
        return false;
    if (effective_filter == ONLINE_SYS_SNES && strcasecmp(r->system, "snes") != 0)
        return false;
    if (effective_filter == ONLINE_SYS_GENESIS && strcasecmp(r->system, "genesis") != 0)
        return false;
    if (effective_filter == ONLINE_SYS_ARCADE && strcasecmp(r->system, "arcade") != 0)
        return false;
    if (ui->mod_filter == ONLINE_FILTER_CLASSIC) return !r->is_modded;
    if (ui->mod_filter == ONLINE_FILTER_MODDED) return r->is_modded;
    return true;
}

static int effective_active_filter(const online_ui_t *ui)
{
    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);
    int cur = (int)ui->sys_filter;
    return pill_list_contains(pills, npills, cur) ? cur : ONLINE_SYS_ALL;
}

int online_ui_visible_rooms(const online_ui_t *ui, int *out_indices)
{
    if (!ui) return 0;
    int eff = effective_active_filter(ui);
    int n = 0;
    for (int i = 0; i < ui->room_count && n < ONLINE_MAX_ROOMS; i++) {
        if (room_passes_filter_ui(ui, &ui->rooms[i], eff)) {
            if (out_indices) out_indices[n] = i;
            n++;
        }
    }
    return n;
}

static int build_visible_rooms(const online_ui_t *ui, int out_indices[ONLINE_MAX_ROOMS])
{
    return online_ui_visible_rooms(ui, out_indices);
}

static void format_patch_kb(uint32_t bytes, char *out, size_t cap)
{
    if (bytes < 1024u) {
        snprintf(out, cap, "%u B", (unsigned)bytes);
    } else if (bytes >= 1024u * 1024u) {
        unsigned mb10 = (unsigned)(((uint64_t)bytes * 10u + 524288u) / (1024u * 1024u));
        snprintf(out, cap, "%u.%u MB", mb10 / 10u, mb10 % 10u);
    } else {
        unsigned kb10 = (unsigned)(((uint64_t)bytes * 10u + 512u) / 1024u);
        if (kb10 >= 100u || (kb10 % 10u) == 0u)
            snprintf(out, cap, "%u KB", (kb10 + 5u) / 10u);
        else
            snprintf(out, cap, "%u.%u KB", kb10 / 10u, kb10 % 10u);
    }
}

static void format_offline_diag(const online_ui_t *ui, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    const char *msg = ui->client.last_error_msg[0] ? ui->client.last_error_msg : "SERVER UNREACHABLE";
    if (ui->client.host[0]) {
        if (ui->client.last_status > 0)
            snprintf(out, cap, "%s (HTTP %d · %s:%u)",
                     msg, ui->client.last_status, ui->client.host, (unsigned)ui->client.port);
        else
            snprintf(out, cap, "%s (%s:%u)",
                     msg, ui->client.host, (unsigned)ui->client.port);
    } else if (ui->client.last_status > 0) {
        snprintf(out, cap, "%s (HTTP %d)", msg, ui->client.last_status);
    } else {
        snprintf(out, cap, "%s", msg);
    }
}

static void draw_centered_or_clipped(online_canvas_t *c, int x0, int w, int y,
                                     const char *s, int col, bool shadow)
{
    int tw = c_narrow_width(s);
    if (tw <= w) c_narrow(c, x0 + (w - tw) / 2, y, s, col, shadow);
    else c_narrow_clipped(c, x0, y, s, col, shadow, w);
}

static const lounge_ring_t *active_chat_ring(const online_ui_t *ui)
{
    if (ui->chat_on_room && ui->in_room) return &ui->room_chat;
    return &ui->lobby_chat;
}

static lounge_ring_t *active_chat_ring_mut(online_ui_t *ui)
{
    if (ui->chat_on_room && ui->in_room) return &ui->room_chat;
    return &ui->lobby_chat;
}

static int collect_visible_lounge_msgs(const online_ui_t *ui, const lounge_ring_t *ring,
                                       int out_idx[ONLINE_LOUNGE_MAX_MSGS])
{
    int n = 0;
    if (!ui || !ring) return 0;
    for (int i = 0; i < ring->count && n < ONLINE_LOUNGE_MAX_MSGS; i++) {
        if (online_lounge_msg_visible(&ui->mute_list, &ring->msgs[i])) {
            if (out_idx) out_idx[n] = i;
            n++;
        }
    }
    return n;
}

static void draw_lounge_news_banner(const online_ui_t *ui, online_canvas_t *c,
                                    int x, int y, int w)
{
    c_bevel_box(c, x, y, w, 12, OP_AMBER_BG, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_GOLD_LO, false, 1);
    c_micro_badge(c, x + 2, y + 1, 29, 10, "NEWS", OP_GOLD, OP_GOLD_HI, OP_BG);
    const char *ann = ui->lounge_announcement[0]
                      ? ui->lounge_announcement
                      : "SCANLINE LOUNGE LIVE * PRESS L/R FOR CHAT";
    c_narrow_clipped(c, x + 34, y + 3, ann, OP_GOLD_HI, true, w - 38);
}

#define CHAT_WRAP_MAX_ROWS    256
#define CHAT_WRAP_CONT_INDENT 8

typedef struct {
    uint8_t msg_vis_idx;
    uint8_t sub_line;
    uint8_t offset;
    uint8_t len;
} chat_wrap_row_t;

typedef struct {
    char pfx[44];
    int pfx_col;
    int txt_col;
    bool pfx_shadow;
} lounge_msg_fmt_t;

static void format_lounge_msg_style(const online_ui_t *ui, const lounge_msg_t *m,
                                    bool highlighted, lounge_msg_fmt_t *out)
{
    bool is_self = (ui->profile.tag[0] && !strcasecmp(m->nick, ui->profile.tag));
    if (m->kind == LOUNGE_MSG_NEWS) {
        snprintf(out->pfx, sizeof out->pfx, "[NEWS] ");
        out->pfx_col = OP_GOLD;
        out->txt_col = OP_GOLD_HI;
        out->pfx_shadow = highlighted;
    } else if (m->kind == LOUNGE_MSG_ROOM) {
        snprintf(out->pfx, sizeof out->pfx, "[ROOM] ");
        out->pfx_col = OP_CYAN;
        out->txt_col = highlighted ? OP_SELTXT : OP_CYAN;
        out->pfx_shadow = true;
    } else if (m->kind == LOUNGE_MSG_INVITE) {
        snprintf(out->pfx, sizeof out->pfx, "[INV] %s: ", m->nick[0] ? m->nick : "HOST");
        out->pfx_col = OP_CYAN;
        out->txt_col = highlighted ? OP_SELTXT : OP_GOLD_HI;
        out->pfx_shadow = true;
    } else if (m->kind == LOUNGE_MSG_ACTION) {
        snprintf(out->pfx, sizeof out->pfx, "* %s ", m->nick[0] ? m->nick : "PLAYER");
        out->pfx_col = OP_ORANGE;
        out->txt_col = OP_GOLD;
        out->pfx_shadow = highlighted;
    } else if (m->kind == LOUNGE_MSG_SYS) {
        snprintf(out->pfx, sizeof out->pfx, "* ");
        out->pfx_col = OP_MUTED;
        out->txt_col = highlighted ? OP_TEXT : OP_DIM;
        out->pfx_shadow = false;
    } else {
        snprintf(out->pfx, sizeof out->pfx, "<%s> ", m->nick[0] ? m->nick : "PLAYER");
        out->pfx_col = is_self ? OP_GOLD : OP_GREEN_HI;
        out->txt_col = highlighted ? OP_SELTXT : OP_TEXT;
        out->pfx_shadow = highlighted;
    }
}

static int wrap_text_spans(const char *text, int first_max_w, int cont_max_w,
                           uint8_t *out_off, uint8_t *out_len, int max_out)
{
    if (max_out <= 0) return 0;
    if (!text || !text[0]) {
        out_off[0] = 0;
        out_len[0] = 0;
        return 1;
    }

    int count = 0;
    const char *p = text;
    while (*p && count < max_out) {
        int avail = (count == 0) ? first_max_w : cont_max_w;
        if (count > 0) {
            while (*p == ' ') p++;
            if (!*p) break;
        }
        if (avail <= 0) {
            if (count == 0 && cont_max_w > 0 && count + 1 < max_out) {
                out_off[count] = (uint8_t)(p - text);
                out_len[count] = 0;
                count++;
                continue;
            }
            avail = 24;
        }

        const char *q = p;
        const char *last_space = NULL;
        int w = 0;
        while (*q) {
            unsigned char ch = 0;
            int n = c_narrow_next_glyph(q, &ch);
            int step = c_narrow_step(ch);
            if (w + step > avail) break;
            if (ch == ' ') last_space = q;
            w += step;
            q += n;
        }

        const char *span_end = q;
        const char *next_p = q;
        if (*q != '\0') {
            if (last_space && last_space > p) {
                span_end = last_space;
                while (span_end > p && span_end[-1] == ' ') span_end--;
                next_p = last_space;
                while (*next_p == ' ') next_p++;
            } else if (count == 0 && first_max_w < cont_max_w && count + 1 < max_out) {
                /* If first word doesn't fit after a long prefix, check whether it fits on line 1 */
                const char *wend = p;
                int word_w = 0;
                while (*wend && *wend != ' ') {
                    unsigned char ch = 0;
                    int n = c_narrow_next_glyph(wend, &ch);
                    word_w += c_narrow_step(ch);
                    wend += n;
                }
                if (word_w <= cont_max_w) {
                    span_end = p;
                    next_p = p;
                } else if (q == p) {
                    unsigned char ch = 0;
                    int n = c_narrow_next_glyph(p, &ch);
                    span_end = p + n;
                    next_p = span_end;
                }
            } else if (q == p) {
                unsigned char ch = 0;
                int n = c_narrow_next_glyph(p, &ch);
                span_end = p + n;
                next_p = span_end;
            }
        }

        out_off[count] = (uint8_t)(p - text);
        out_len[count] = (uint8_t)(span_end - p);
        count++;
        p = next_p;
    }
    return count > 0 ? count : 1;
}

int online_ui_wrap_chat_lines(const char *text, int first_max_w, int cont_max_w,
                              char out_lines[][ONLINE_LOUNGE_TEXT_MAX], int max_out)
{
    uint8_t offs[16], lens[16];
    if (!out_lines || max_out <= 0) return 0;
    int cap = max_out > 16 ? 16 : max_out;
    int n = wrap_text_spans(text, first_max_w, cont_max_w, offs, lens, cap);
    for (int i = 0; i < n; i++) {
        size_t l = lens[i];
        if (l >= ONLINE_LOUNGE_TEXT_MAX) l = ONLINE_LOUNGE_TEXT_MAX - 1;
        if (text && l > 0) memcpy(out_lines[i], text + offs[i], l);
        out_lines[i][l] = 0;
    }
    return n;
}

static int build_chat_wrap_rows(const online_ui_t *ui, const lounge_ring_t *ring,
                                const int *vis_idx, int vis_cnt, bool tate,
                                chat_wrap_row_t out_rows[CHAT_WRAP_MAX_ROWS],
                                int msg_first_row[ONLINE_LOUNGE_MAX_MSGS],
                                int msg_last_row[ONLINE_LOUNGE_MAX_MSGS])
{
    int sw = (tate ? ONLINE_TATE_SAFE_X1 : ONLINE_SAFE_X1) -
             (tate ? ONLINE_TATE_SAFE_X0 : ONLINE_SAFE_X0);
    int line_w = sw - 12;
    int bw = tate ? 30 : 38;
    int cur_sel = ui->chat_sel;
    if (cur_sel < 0) cur_sel = 0;
    if (cur_sel >= vis_cnt) cur_sel = vis_cnt > 0 ? vis_cnt - 1 : 0;

    int total = 0;
    for (int i = 0; i < vis_cnt && total < CHAT_WRAP_MAX_ROWS; i++) {
        const lounge_msg_t *m = &ring->msgs[vis_idx[i]];
        bool is_sel = (ui->chat_focus_history && i == cur_sel);
        bool joinable = ((m->kind == LOUNGE_MSG_ROOM || m->kind == LOUNGE_MSG_INVITE) &&
                         m->room_id[0] != 0);
        lounge_msg_fmt_t fmt;
        format_lounge_msg_style(ui, m, is_sel, &fmt);
        int pw = c_narrow_width(fmt.pfx) + 2;
        int first_line_w = (is_sel && joinable) ? (line_w - (bw + 4)) : line_w;
        int first_max_w = first_line_w - pw;
        int cont_max_w = line_w - CHAT_WRAP_CONT_INDENT;
        if (cont_max_w < 24) cont_max_w = 24;

        uint8_t offs[12], lens[12];
        int max_take = CHAT_WRAP_MAX_ROWS - total;
        if (max_take > 12) max_take = 12;
        int n = wrap_text_spans(m->text, first_max_w, cont_max_w, offs, lens, max_take);
        if (msg_first_row) msg_first_row[i] = total;
        for (int s = 0; s < n && total < CHAT_WRAP_MAX_ROWS; s++) {
            out_rows[total].msg_vis_idx = (uint8_t)i;
            out_rows[total].sub_line = (uint8_t)s;
            out_rows[total].offset = offs[s];
            out_rows[total].len = lens[s];
            total++;
        }
        if (msg_last_row) msg_last_row[i] = total > 0 ? total - 1 : 0;
    }
    return total;
}

static void draw_lounge_msg_line(const online_ui_t *ui, online_canvas_t *c,
                                 int x, int y, int max_w,
                                 const lounge_msg_t *m, bool highlighted)
{
    if (!m || max_w <= 12) return;
    lounge_msg_fmt_t fmt;
    format_lounge_msg_style(ui, m, highlighted, &fmt);
    int pw = c_narrow_width(fmt.pfx) + 2;
    c_narrow_clipped(c, x, y, fmt.pfx, fmt.pfx_col, fmt.pfx_shadow, max_w);
    if (max_w - pw > 6) {
        c_narrow_clipped(c, x + pw, y, m->text, fmt.txt_col, highlighted, max_w - pw);
    }
}

static void draw_lobbies_tate(const online_ui_t *ui, online_canvas_t *c)
{
    draw_header_tabs(ui, c);

    /* Top Gold Announcement Banner (x:16..224, y:32..44) */
    draw_lounge_news_banner(ui, c, ONLINE_TATE_SAFE_X0, 32, ONLINE_TATE_SAFE_X1 - ONLINE_TATE_SAFE_X0);

    int vis_idx[ONLINE_MAX_ROOMS];
    int vis_count = build_visible_rooms(ui, vis_idx);
    int cur_sel = ui->room_sel;
    if (cur_sel >= vis_count) cur_sel = vis_count > 0 ? vis_count - 1 : 0;
    int cur_top = ui->room_top;
    if (cur_top > cur_sel) cur_top = cur_sel;

    /* Unified dynamic live-only system pills: ALL + live systems (NES/SNES/GEN/ARC/TATE)
     * with [TATE] unmistakably highlighted and [ALL] unselected. Strictly inside x:16..224. */
    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);
    int eff_filter = effective_active_filter(ui);

    int px = ONLINE_TATE_SAFE_X0;
    for (int i = 0; i < npills; i++) {
        online_sys_filter_t sf = (online_sys_filter_t)pills[i];
        const char *lbl = online_ui_sys_pill_label(sf);
        int pw = (sf == ONLINE_SYS_TATE) ? 28 : ((sf == ONLINE_SYS_SNES) ? 26 : 20);
        bool act = ((int)sf == eff_filter);
        if (act && sf == ONLINE_SYS_TATE) {
            c_micro_badge(c, px, 46, pw, 12, lbl, OP_CYAN, OP_WHITE, OP_BG);
        } else if (act) {
            c_micro_badge(c, px, 47, pw, 10, lbl, OP_SEL, OP_GOLD, OP_SELTXT);
        } else {
            c_micro_badge(c, px, 47, pw, 10, lbl, OP_BAND_LO, OP_SUBLINE, OP_DIM);
        }
        px += pw + 2;
    }

    char live_str[24];
    if (ui->authenticated)
        snprintf(live_str, sizeof live_str, "%d LIVE", vis_count);
    else
        snprintf(live_str, sizeof live_str, "OFFLINE");
    c_narrow_right(c, ONLINE_TATE_SAFE_X1, 49, live_str, ui->authenticated ? OP_GREEN : OP_ORANGE, false);

    /* Column header strip */
    c_hline(c, 16, 60, 208, OP_SUBLINE);
    c_narrow(c, 20, 62, "TATE ROOMS (2/<>:SYS)", OP_MUTED, false);
    c_narrow(c, 147, 62, "PING", OP_MUTED, false);
    c_narrow_right(c, 222, 62, "ROM", OP_MUTED, false);
    c_hline(c, 16, 70, 208, OP_SUBLINE);

    const online_room_summary_t *sel_room = NULL;
    const online_rom_entry_t *sel_match = NULL;

    if (vis_count == 0) {
        int tate_rom_cnt = 0;
        for (int i = 0; i < ui->roms.count; i++)
            if (ui->roms.items[i].core == ARCADE_TATE) tate_rom_cnt++;

        c_bevel_box(c, 16, 82, 208, 128, OP_CARD_HI, OP_CARD_LO,
                    OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        const char *empty_hdr = !ui->authenticated ? "OFFLINE MODE" : "NO TATE LOBBIES";
        int ew = (int)strlen(empty_hdr) * 8;
        c_text8(c, 16 + (208 - ew) / 2, 98, empty_hdr, OP_GOLD, true, -1);
        if (!ui->authenticated) {
            char diag[96];
            format_offline_diag(ui, diag, sizeof diag);
            draw_centered_or_clipped(c, 20, 200, 116, diag, OP_ORANGE, false);
            c_narrow_center(c, 16, 208, 130, "CHECK SERVER IN ONLINE.CFG", OP_TEXT, false);
            c_narrow_center(c, 16, 208, 146, "ONLY VERTICAL TATE ROOMS SHOWN", OP_CYAN, false);
            c_narrow_center(c, 16, 208, 160, "2 OR </>: SYS  \xc2\xb7  1: CODE", OP_DIM, false);
        } else {
            c_narrow_center(c, 16, 208, 122, "PRESS + TO HOST A TATE GAME", OP_TEXT, false);
            c_narrow_center(c, 16, 208, 138, "ONLY VERTICAL TATE ROOMS SHOWN", OP_CYAN, false);
            c_narrow_center(c, 16, 208, 154, "2 OR </>: SYS  \xc2\xb7  1: CODE", OP_DIM, false);
        }
        char rc[48];
        snprintf(rc, sizeof rc, "%d TATE ZIPS INDEXED ON SD", tate_rom_cnt);
        c_narrow_center(c, 16, 208, 178, rc, OP_GREEN_HI, false);
    } else {
        int y = 72;
        const int row_h = 33, gap = 3;
        for (int row = 0; row < 5 && (cur_top + row) < vis_count; row++) {
            int vidx = cur_top + row;
            const online_room_summary_t *r = &ui->rooms[vis_idx[vidx]];
            bool is_sel = (vidx == cur_sel);
            bool is_full = (r->players >= r->max_players && r->max_players > 0);
            const online_rom_entry_t *match = online_rom_index_find_sha_cached(&ui->roms, ARCADE_TATE, false, r->rom_sha256);
            if (!match) match = online_rom_index_find_sha_cached(&ui->roms, ARCADE_TATE, true, r->rom_sha256);

            if (is_sel) {
                sel_room = r;
                sel_match = match;
            }

            if (is_sel) {
                c_bevel_box(c, 16, y, 208, row_h, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, 17, y + 1, 2, row_h - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, 16, y, 208, row_h, OP_CARD_HI, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }

            int title_c = is_sel ? OP_SELTXT : (is_full ? OP_DIM : OP_TEXT);
            int sub_c   = is_sel ? OP_GOLD_HI : (is_full ? OP_MUTED : OP_DIM);

            /* Line 1: Title (8x8, max 16 chars) + Core pill + [TATE] pill */
            c_text8(c, 22, y + 3, r->title, title_c, true, 16);
            tate_core_badge_t cf = tate_core_from_engine(r->engine);
            const char *clbl = tate_core_badge_label(cf);
            int cbg = (cf == TATE_BADGE_CPS1) ? OP_AMBER_BG
                    : (cf == TATE_BADGE_CPS2) ? OP_BLUE_BG
                    : (cf == TATE_BADGE_MAME) ? OP_GREEN_BG : OP_BAND;
            int cbd = (cf == TATE_BADGE_CPS1) ? OP_ORANGE
                    : (cf == TATE_BADGE_CPS2) ? OP_PURPLE
                    : (cf == TATE_BADGE_MAME) ? OP_GREEN : OP_LINE;
            c_micro_badge(c, 159, y + 2, 28, 10, clbl, cbg, is_sel ? OP_GOLD_HI : cbd, OP_WHITE);
            c_micro_badge(c, 189, y + 2, 30, 10, "TATE", OP_CYAN_BG, is_sel ? OP_GOLD_HI : OP_CYAN, OP_WHITE);

            /* Line 2: Host · P/Max | Ping | ROM status */
            char meta[64];
            int maxp = (r->max_players > 0 && r->max_players <= 9) ? r->max_players : 2;
            int curp = (r->players >= 0 && r->players <= 9) ? r->players : 0;
            snprintf(meta, sizeof meta, "%s \xc2\xb7 %d/%d",
                     r->host_tag[0] ? r->host_tag : "HOST", curp, maxp);
            c_narrow_clipped(c, 22, y + 18, meta, sub_c, is_sel, 114);

            int pms = r->ping_ms > 0 ? r->ping_ms : (ui->server_ping_ms > 0 ? ui->server_ping_ms : 24);
            if (pms > 999) pms = 999;
            int pcol_id = ping_color(pms);
            c_draw_signal_bars(c, 139, y + 18, ping_bars(pms), pcol_id);
            char pstr[16];
            snprintf(pstr, sizeof pstr, "%dMS", pms);
            c_narrow(c, 148, y + 18, pstr, pcol_id, true);

            if (is_full)
                c_micro_badge(c, 179, y + 16, 40, 11, "FULL", OP_BAND, OP_SUBLINE, OP_DIM);
            else if (match)
                c_micro_badge(c, 179, y + 16, 40, 11, "MATCH", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);
            else
                c_micro_badge(c, 179, y + 16, 40, 11, "NO ROM", OP_SELRED, OP_RED, OP_RED_HI);

            y += row_h + gap;
        }
    }

    /* Bottom 2-line live #lobby pulse strip (y=251..287) */
    c_hline(c, 16, 251, 208, OP_LINE);
    c_fill(c, 16, 252, 208, 36, OP_CARD);
    int lvis[ONLINE_LOUNGE_MAX_MSGS];
    int lcnt = collect_visible_lounge_msgs(ui, &ui->lobby_chat, lvis);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_fill(c, 18, 257, 3, 3, ui->toast_is_err ? OP_RED : OP_GOLD);
        c_narrow_clipped(c, 24, 255, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 198);
        if (lcnt > 0) {
            draw_lounge_msg_line(ui, c, 18, 267, 204, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
        } else {
            c_narrow(c, 18, 267, "#LOBBY: PRESS R TO OPEN CHAT", OP_DIM, false);
        }
    } else if (lcnt > 0) {
        if (lcnt >= 2) {
            draw_lounge_msg_line(ui, c, 18, 255, 204, &ui->lobby_chat.msgs[lvis[lcnt - 2]], false);
            draw_lounge_msg_line(ui, c, 18, 266, 204, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
        } else {
            draw_lounge_msg_line(ui, c, 18, 255, 204, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
            c_narrow(c, 18, 266, "#LOBBY LIVE \xc2\xb7 PRESS R TO CHAT", OP_MUTED, false);
        }
    } else if (sel_room) {
        char line1[80], line2[64];
        snprintf(line1, sizeof line1, "%.18s \xc2\xb7 %s",
                 sel_match ? sel_match->title : sel_room->title,
                 sel_match ? "ZIP MATCH" : "NO ZIP");
        c_narrow_clipped(c, 18, 255, line1, sel_match ? OP_GREEN_HI : OP_RED_HI, true, 170);
        snprintf(line2, sizeof line2, "CODE:%s \xc2\xb7 R:CHAT", sel_room->code);
        c_narrow_clipped(c, 18, 266, line2, OP_GOLD, false, 204);
    } else {
        c_narrow(c, 18, 255, "#LOBBY: NO MESSAGES YET", OP_DIM, false);
        c_narrow(c, 18, 266, "PRESS R TO OPEN SCANLINE CHAT", OP_MUTED, false);
    }
    if (sel_room) {
        char code_s[48];
        snprintf(code_s, sizeof code_s, "#LOBBY \xc2\xb7 CODE:%s \xc2\xb7 %d/%d",
                 sel_room->code, cur_sel + 1, vis_count);
        c_narrow_clipped(c, 18, 277, code_s, OP_MUTED, false, 204);
    } else {
        c_narrow(c, 18, 277, "#LOBBY PULSE \xc2\xb7 R:CHAT", OP_MUTED, false);
    }

    const char *keys[4] = { "A", "+", "1", "B" };
    const char *lbls[4] = { "JOIN", "HOST", "CODE", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GOLD, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

static void draw_lobbies_screen(const online_ui_t *ui, online_canvas_t *c)
{
    if (c->rot90) {
        draw_lobbies_tate(ui, c);
        return;
    }

    draw_header_tabs(ui, c);

    /* Top Gold Announcement Bar (x:16..304, y:32..44) */
    draw_lounge_news_banner(ui, c, ONLINE_SAFE_X0, 32, ONLINE_SAFE_X1 - ONLINE_SAFE_X0);

    int vis_idx[ONLINE_MAX_ROOMS];
    int vis_count = build_visible_rooms(ui, vis_idx);
    int cur_sel = ui->room_sel;
    if (cur_sel >= vis_count) cur_sel = vis_count > 0 ? vis_count - 1 : 0;
    int cur_top = ui->room_top;
    if (cur_top > cur_sel) cur_top = cur_sel;

    /* Sub-header: Unified dynamic live-only system pills + ALL|CLASSIC|MODDED + live count. */
    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);
    int eff_sys = effective_active_filter(ui);

    int px = ONLINE_SAFE_X0;
    if (npills > 1) {
        for (int i = 0; i < npills; i++) {
            online_sys_filter_t sf = (online_sys_filter_t)pills[i];
            const char *lbl = online_ui_sys_pill_label(sf);
            int pw = (sf == ONLINE_SYS_SNES || sf == ONLINE_SYS_TATE) ? 26 : 20;
            bool act = ((int)sf == eff_sys);
            int bg = OP_BAND_LO, bd = OP_SUBLINE, tc = (sf == ONLINE_SYS_TATE) ? OP_CYAN : OP_DIM;
            if (act) {
                if (sf == ONLINE_SYS_TATE)         { bg = OP_CYAN;     bd = OP_WHITE;  tc = OP_BG; }
                else if (sf == ONLINE_SYS_ARCADE)  { bg = OP_AMBER_BG; bd = OP_ORANGE; tc = OP_WHITE; }
                else if (sf == ONLINE_SYS_GENESIS) { bg = OP_BLUE_BG;  bd = OP_BLUE;   tc = OP_SELTXT; }
                else if (sf == ONLINE_SYS_SNES)    { bg = OP_BLUE_BG;  bd = OP_PURPLE; tc = OP_SELTXT; }
                else if (sf == ONLINE_SYS_NES)     { bg = OP_AMBER_BG; bd = OP_GOLD;   tc = OP_GOLD_HI; }
                else                               { bg = OP_SEL;      bd = OP_GOLD;   tc = OP_SELTXT; }
            }
            c_micro_badge(c, px, 46, pw, 10, lbl, bg, bd, tc);
            px += pw + 2;
        }
        c_vline(c, px + 1, 47, 8, OP_SUBLINE);
        px += 4;
    }

    bool compact_mod = (npills >= 6);
    const char *flbls[3] = { "ALL", compact_mod ? "STD" : "CLASSIC", compact_mod ? "MOD" : "MODDED" };
    const int fw[3] = { 20, compact_mod ? 22 : 43, compact_mod ? 22 : 38 };
    for (int i = 0; i < 3; i++) {
        bool act = ((int)ui->mod_filter == i);
        int bg = act ? (i == 2 ? OP_BLUE_BG : OP_SEL) : OP_BAND_LO;
        int bd = act ? (i == 2 ? OP_PURPLE : OP_GOLD) : OP_SUBLINE;
        int tc = act ? OP_SELTXT : OP_DIM;
        c_micro_badge(c, px, 46, fw[i], 10, flbls[i], bg, bd, tc);
        px += fw[i] + 2;
    }

    char live_str[24];
    if (ui->authenticated)
        snprintf(live_str, sizeof live_str, "%d LIVE", vis_count);
    else
        snprintf(live_str, sizeof live_str, "OFFLINE");
    c_narrow_right(c, 304, 48, live_str, ui->authenticated ? OP_GREEN : OP_ORANGE, false);

    /* Column header strip */
    c_hline(c, 16, 58, 288, OP_SUBLINE);
    c_narrow(c, 22, 60, "GAME / HOST (L/R:TAB 2:SYS)", OP_MUTED, false);
    c_narrow(c, 202, 60, "PING", OP_MUTED, false);
    c_narrow(c, 236, 60, "PLR", OP_MUTED, false);
    c_narrow(c, 269, 60, "ROM", OP_MUTED, false);
    c_hline(c, 16, 67, 288, OP_SUBLINE);

    int y = 69;
    const int row_h = 26, gap = 2;
    const online_room_summary_t *sel_room = NULL;
    const online_rom_entry_t *sel_match = NULL;

    if (vis_count == 0) {
        c_bevel_box(c, 16, 74, 288, 96, OP_CARD_HI, OP_CARD_LO,
                    OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        const char *empty_hdr = !ui->authenticated ? "OFFLINE MODE"
                                : (eff_sys == ONLINE_SYS_ARCADE ? "NO ARCADE LOBBIES"
                                : (eff_sys == ONLINE_SYS_GENESIS ? "NO GENESIS LOBBIES"
                                : (eff_sys == ONLINE_SYS_SNES ? "NO SNES LOBBIES"
                                : (eff_sys == ONLINE_SYS_NES ? "NO NES LOBBIES"
                                : (ui->mod_filter == ONLINE_FILTER_MODDED ? "NO MODDED LOBBIES"
                                : (ui->mod_filter == ONLINE_FILTER_CLASSIC ? "NO CLASSIC LOBBIES"
                                : "NO LIVE LOBBIES"))))));
        int eh_w = (int)strlen(empty_hdr) * 8;
        c_text8(c, 16 + (288 - eh_w) / 2, 86, empty_hdr, OP_GOLD, true, -1);
        if (!ui->authenticated) {
            char diag[96];
            format_offline_diag(ui, diag, sizeof diag);
            draw_centered_or_clipped(c, 22, 276, 104, diag, OP_ORANGE, false);
            c_narrow_center(c, 16, 288, 118,
                            "CHECK SERVER URL IN SD:/MENU240/ONLINE.CFG",
                            OP_TEXT, false);
        } else {
            c_narrow_center(c, 16, 288, 106,
                            "PRESS + TO HOST NES / SNES / GEN / ARCADE",
                            OP_TEXT, false);
            c_narrow_center(c, 16, 288, 120,
                            "R: OPEN #LOBBY CHAT \xc2\xb7 2: SYS \xc2\xb7 1: CODE", OP_DIM, false);
        }
        int online_p = ui->patches.count + ui->snes_patches.count + ui->genesis_patches.count;
        int total_p = ui->total_sd_patches > online_p ? ui->total_sd_patches : online_p;
        char rom_cnt[72];
        snprintf(rom_cnt, sizeof rom_cnt, "%d ROMS \xc2\xb7 %d %s ON SD",
                 ui->roms.count, total_p, total_p == 1 ? "PATCH" : "PATCHES");
        c_narrow_center(c, 16, 288, 140, rom_cnt, OP_GREEN_HI, false);
    } else {
        for (int row = 0; row < 4 && (cur_top + row) < vis_count; row++) {
            int vidx = cur_top + row;
            const online_room_summary_t *r = &ui->rooms[vis_idx[vidx]];
            bool is_sel = (vidx == cur_sel);
            bool is_full = (r->players >= r->max_players && r->max_players > 0);
            bool is_snes = !strcasecmp(r->system, "snes");
            bool is_gen  = !strcasecmp(r->system, "genesis");
            bool is_arc  = !strcasecmp(r->system, "arcade");
            bool is_tate = !strcasecmp(r->system, "tate");
            enum core rcore = core_from_system_str(r->system);
            const online_patch_index_t *pidx = patches_for_system(ui, r->system);
            const online_rom_entry_t *match = online_rom_index_find_sha_cached(&ui->roms, rcore, false, r->rom_sha256);
            if (!match) match = online_rom_index_find_sha_cached(&ui->roms, rcore, true, r->rom_sha256);
            const online_rom_entry_t *base_match =
                (r->is_modded && r->base_rom_sha256[0])
                    ? online_rom_index_find_sha_cached(&ui->roms, rcore, false, r->base_rom_sha256)
                    : NULL;
            if (!base_match && r->is_modded && r->base_rom_sha256[0])
                base_match = online_rom_index_find_sha_cached(&ui->roms, rcore, true, r->base_rom_sha256);
            const online_patch_entry_t *local_patch =
                (r->is_modded && r->patch.present)
                    ? online_patch_index_find_sha(pidx, r->patch.sha256)
                    : NULL;
            bool can_local_mod = (base_match != NULL && local_patch != NULL);
            bool can_host_dl   = (r->is_modded && base_match != NULL && r->patch.available);

            if (is_sel) {
                sel_room = r;
                sel_match = match ? match : (can_local_mod ? base_match : NULL);
            }

            if (is_sel) {
                c_bevel_box(c, 16, y, 288, row_h, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, 17, y + 1, 2, row_h - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, 16, y, 288, row_h, OP_CARD_HI, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }

            int title_c = is_sel ? OP_SELTXT : (is_full ? OP_DIM : OP_TEXT);
            int sub_c   = is_sel ? OP_GOLD_HI : (is_full ? OP_MUTED : OP_DIM);
            int plr_c   = is_sel ? OP_SELTXT : (is_full ? OP_MUTED : OP_TEXT);

            /* Line 1: Title (8x8) + [NES]/[FDS]/[SNES]/[GEN]/[ARC]/[TATE] + optional [MOD] badge */
            int max_chars = (is_snes || is_tate) ? (r->is_modded ? 13 : 17) : (r->is_modded ? 14 : 18);
            int tw = c_text8(c, 23, y + 3, r->title, title_c, true, max_chars);
            int tag_x = 23 + tw + 4;
            if (is_tate) {
                if (tag_x + 27 <= 193) {
                    c_micro_badge(c, tag_x, y + 2, 27, 10, "TATE",
                                  OP_CYAN_BG,
                                  is_sel ? OP_GOLD_HI : OP_CYAN,
                                  OP_WHITE);
                    tag_x += 29;
                }
            } else if (is_arc) {
                if (tag_x + 21 <= 193) {
                    c_micro_badge(c, tag_x, y + 2, 21, 10, "ARC",
                                  OP_AMBER_BG,
                                  is_sel ? OP_GOLD_HI : OP_ORANGE,
                                  OP_WHITE);
                    tag_x += 23;
                }
            } else if (is_gen) {
                if (tag_x + 21 <= 193) {
                    c_micro_badge(c, tag_x, y + 2, 21, 10, "GEN",
                                  OP_BLUE_BG,
                                  is_sel ? OP_GOLD_HI : OP_BLUE,
                                  OP_WHITE);
                    tag_x += 23;
                }
            } else if (is_snes) {
                if (tag_x + 27 <= 193) {
                    c_micro_badge(c, tag_x, y + 2, 27, 10, "SNES",
                                  OP_BLUE_BG,
                                  is_sel ? OP_GOLD_HI : OP_PURPLE,
                                  OP_WHITE);
                    tag_x += 29;
                }
            } else if (tag_x + 21 <= 193) {
                c_micro_badge(c, tag_x, y + 2, 21, 10,
                              !strcasecmp(r->system, "fds") ? "FDS" : "NES",
                              is_sel ? OP_SEL_LO : OP_BAND,
                              is_sel ? OP_GOLD : OP_LINE,
                              is_sel ? OP_GOLD_HI : OP_GOLD);
                tag_x += 23;
            }
            if (r->is_modded && tag_x + 25 <= 193) {
                c_micro_badge(c, tag_x, y + 2, 25, 10, "MOD",
                              OP_BLUE_BG, OP_PURPLE, OP_WHITE);
            }

            /* Line 2: Host · Patch info (if modded) or wired-in engine · PUBLIC */
            char meta[96];
            const char *eng_lbl = online_engine_short_label(r->engine);
            if (!r->engine[0]) {
                eng_lbl = is_gen ? "GENPLUS-GX"
                        : (is_snes ? "SNES9XGX"
                        : ((is_arc || is_tate) ? "FBA2012" : "FCEUGX"));
            }
            if (r->is_modded && r->patch.present && r->patch.name[0]) {
                char kbs[20];
                format_patch_kb(r->patch.size, kbs, sizeof kbs);
                snprintf(meta, sizeof meta, "HOST: %s \xc2\xb7 %s %s",
                         r->host_tag[0] ? r->host_tag : "HOST",
                         kbs,
                         !strcasecmp(r->patch.format, "bps") ? "BPS" : "IPS");
            } else {
                const char *hname = r->host_tag[0] ? r->host_tag : "HOST";
                const char *vstr = !strcasecmp(r->visibility, "private") ? "PRIVATE" : "PUBLIC";
                snprintf(meta, sizeof meta, "HOST: %s \xc2\xb7 %s \xc2\xb7 %s", hname, eng_lbl, vstr);
                if (c_narrow_width(meta) > 170)
                    snprintf(meta, sizeof meta, "%s \xc2\xb7 %s \xc2\xb7 %s", hname, eng_lbl, vstr);
            }
            c_narrow_clipped(c, 23, y + 15, meta, sub_c, is_sel, 170);

            /* Right columns: Ping | Players | ROM/MOD badge */
            int pms = r->ping_ms > 0 ? r->ping_ms : (ui->server_ping_ms > 0 ? ui->server_ping_ms : 24);
            if (pms > 999) pms = 999;
            int pcol_id = ping_color(pms);
            c_draw_signal_bars(c, 194, y + 9, ping_bars(pms), pcol_id);
            char pstr[16];
            snprintf(pstr, sizeof pstr, "%dMS", pms);
            c_narrow(c, 203, y + 9, pstr, pcol_id, true);

            char plr[16];
            int maxp = (r->max_players > 0 && r->max_players <= 9) ? r->max_players : 2;
            int curp = (r->players >= 0 && r->players <= 9) ? r->players : 0;
            snprintf(plr, sizeof plr, "%d/%d", curp, maxp);
            c_narrow(c, 236, y + 9, plr, plr_c, true);

            if (is_full) {
                c_micro_badge(c, 257, y + 7, 42, 11, "FULL", OP_BAND, OP_SUBLINE, OP_DIM);
            } else if (match || can_local_mod) {
                c_micro_badge(c, 257, y + 7, 42, 11, "MATCH", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);
            } else if (can_host_dl) {
                c_micro_badge(c, 257, y + 7, 42, 11, "GET MOD", OP_CYAN_BG, OP_CYAN, OP_WHITE);
            } else {
                c_micro_badge(c, 257, y + 7, 42, 11, "NO ROM", OP_SELRED, OP_RED, OP_RED_HI);
            }

            y += row_h + gap;
        }
    }

    /* Bottom 2-line live #lobby pulse strip (x:16..304, y:181..207) */
    c_hline(c, 16, 181, 288, OP_LINE);
    c_fill(c, 16, 182, 288, 25, OP_CARD);
    int lvis[ONLINE_LOUNGE_MAX_MSGS];
    int lcnt = collect_visible_lounge_msgs(ui, &ui->lobby_chat, lvis);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_fill(c, 18, 187, 3, 3, ui->toast_is_err ? OP_RED : OP_GOLD);
        c_narrow_clipped(c, 24, 185, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 276);
        if (lcnt > 0) {
            draw_lounge_msg_line(ui, c, 18, 196, 282, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
        } else {
            c_narrow(c, 18, 196, "#LOBBY: PRESS R TO OPEN SCANLINE CHAT", OP_DIM, false);
        }
    } else if (lcnt > 0) {
        if (lcnt >= 2) {
            draw_lounge_msg_line(ui, c, 18, 185, 250, &ui->lobby_chat.msgs[lvis[lcnt - 2]], false);
            draw_lounge_msg_line(ui, c, 18, 196, 250, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
        } else {
            draw_lounge_msg_line(ui, c, 18, 185, 250, &ui->lobby_chat.msgs[lvis[lcnt - 1]], false);
            c_narrow(c, 18, 196, "#LOBBY LIVE \xc2\xb7 PRESS R TO CHAT", OP_MUTED, false);
        }
        c_micro_badge(c, 270, 184, 32, 10, "#LOB", OP_BAND, OP_LINE, OP_GOLD);
        if (sel_room && sel_room->code[0]) {
            c_narrow_right(c, 302, 196, sel_room->code, OP_DIM, false);
        }
    } else if (sel_room) {
        char line1[96], line2[96];
        snprintf(line1, sizeof line1, "%.30s \xc2\xb7 %s",
                 sel_match ? sel_match->title : sel_room->title,
                 sel_match ? "SHA-256 MATCH" : "NOT ON SD");
        c_narrow_clipped(c, 18, 185, line1, sel_match ? OP_GREEN_HI : OP_RED_HI, true, 244);
        snprintf(line2, sizeof line2, "CODE: %s \xc2\xb7 R: OPEN #LOBBY CHAT", sel_room->code);
        c_narrow_clipped(c, 18, 196, line2, OP_DIM, false, 280);
    } else {
        c_fill(c, 18, 187, 3, 3, OP_GOLD);
        c_narrow(c, 24, 185, "#LOBBY: SCANLINE LOUNGE READY", OP_TEXT, true);
        c_narrow(c, 18, 196, "PRESS R FOR IRC CHAT \xc2\xb7 ONLINE ROSTER", OP_DIM, false);
    }

    const char *keys[4] = { "A", "+", "1", "B" };
    const char *lbls[4] = { "JOIN", "HOST", "CODE", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GOLD, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

/* ------------------------- Scanline Lounge: CHAT Tab ----------------------- */

static const char *const QUICKCHAT_ITEMS[8] = {
    "GGs!",
    "Rematch?",
    "Join my room!",
    "Good connection!",
    "Up for SNES?",
    "Up for Arcade?",
    "Up for Shmups?",
    "1 min / BRB",
};

static const char *const QUICKCHAT_CATS[8] = {
    "MATCH", "MATCH", "INVITE", "NET", "LFG", "LFG", "LFG", "STATUS"
};

static const char *const OSK_LOWER[4][10] = {
    { "1","2","3","4","5","6","7","8","9","0" },
    { "q","w","e","r","t","y","u","i","o","p" },
    { "a","s","d","f","g","h","j","k","l","/" },
    { "z","x","c","v","b","n","m",".",",","-" },
};

static const char *const OSK_UPPER[4][10] = {
    { "!","@","#","$","%","^","&","*","(",")" },
    { "Q","W","E","R","T","Y","U","I","O","P" },
    { "A","S","D","F","G","H","J","K","L","?" },
    { "Z","X","C","V","B","N","M",":","_","!" },
};

static void draw_chat_input_bar(const online_ui_t *ui, online_canvas_t *c,
                                int x, int y, int w, int h, bool focused)
{
    c_bevel_box(c, x, y, w, h,
                focused ? OP_CARD_HI : OP_MODAL,
                OP_MODAL,
                focused ? OP_GOLD : OP_SUBLINE,
                focused ? OP_GOLD_HI : OP_BAND_HI,
                OP_SHADOW, false, 1);

    c_narrow(c, x + 5, y + 6, ">", focused ? OP_GOLD_HI : OP_MUTED, true);

    const char *hint = "A:OSK";
    int hw = c_narrow_width(hint) + 8;
    if (hw < 24) hw = 24;
    c_micro_badge(c, x + w - hw - 3, y + (h - 11) / 2, hw, 11, hint,
                  focused ? OP_AMBER_BG : OP_BAND,
                  focused ? OP_GOLD : OP_SUBLINE,
                  focused ? OP_GOLD_HI : OP_DIM);

    int text_x = x + 13;
    int max_tw = w - hw - 20;
    int len = (int)strlen(ui->chat_input);
    int cur = ui->chat_cursor;
    if (cur < 0) cur = 0;
    if (cur > len) cur = len;

    if (len == 0) {
        const char *ph = "PRESS A TO TYPE OR X QUICK-CHAT";
        if (c_narrow_width(ph) > max_tw) ph = "A: TYPE \xc2\xb7 X: QUICK-CHAT";
        c_narrow_clipped(c, text_x, y + 6, ph, OP_MUTED, false, max_tw);
        if (focused && ((ui->frame / 20u) & 1u) == 0u) {
            c_fill(c, text_x, y + 5, 2, 9, OP_GOLD_HI);
        }
        return;
    }

    /* Scroll text horizontally so cursor is always visible inside input well */
    int start = 0;
    while (start < cur) {
        char seg[ONLINE_LOUNGE_TEXT_MAX];
        int seg_n = cur - start;
        if (seg_n >= (int)sizeof seg) seg_n = (int)sizeof seg - 1;
        memcpy(seg, ui->chat_input + start, (size_t)seg_n);
        seg[seg_n] = 0;
        if (c_narrow_width(seg) + 6 <= max_tw) break;
        start++;
    }
    c_narrow_clipped(c, text_x, y + 6, ui->chat_input + start, OP_SELTXT, true, max_tw);

    if (focused && ((ui->frame / 20u) & 1u) == 0u) {
        char seg[ONLINE_LOUNGE_TEXT_MAX];
        int seg_n = cur - start;
        if (seg_n < 0) seg_n = 0;
        if (seg_n >= (int)sizeof seg) seg_n = (int)sizeof seg - 1;
        memcpy(seg, ui->chat_input + start, (size_t)seg_n);
        seg[seg_n] = 0;
        int cx = text_x + (seg_n > 0 ? c_narrow_width(seg) + 2 : 0);
        if (cx < text_x + max_tw) {
            c_fill(c, cx, y + 5, 2, 9, OP_GOLD_HI);
        }
    }
}

static void draw_chat_common(const online_ui_t *ui, online_canvas_t *c, bool tate)
{
    draw_header_tabs(ui, c);

    int sx0 = tate ? ONLINE_TATE_SAFE_X0 : ONLINE_SAFE_X0;
    int sx1 = tate ? ONLINE_TATE_SAFE_X1 : ONLINE_SAFE_X1;
    int sw  = sx1 - sx0;

    /* Channel strip (y=32..44) */
    bool on_room = (ui->chat_on_room && ui->in_room);
    c_micro_badge(c, sx0, 33, 44, 10, "#LOBBY",
                  !on_room ? OP_SEL : OP_BAND_LO,
                  !on_room ? OP_GOLD : OP_SUBLINE,
                  !on_room ? OP_SELTXT : OP_DIM);
    c_micro_badge(c, sx0 + 47, 33, 42, 10, "#ROOM",
                  on_room ? OP_CYAN_BG : OP_BAND_LO,
                  on_room ? OP_CYAN : (ui->in_room ? OP_LINE : OP_SUBLINE),
                  on_room ? OP_WHITE : (ui->in_room ? OP_TEXT : OP_MUTED));

    char stat[32];
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_right(c, sx1, 35, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, false);
    } else {
        snprintf(stat, sizeof stat, "%d ONLINE \xc2\xb7 2:CH", ui->online_player_count);
        c_narrow_right(c, sx1, 35, stat, ui->authenticated ? OP_GREEN_HI : OP_ORANGE, false);
    }

    /* Recessed IRC terminal box */
    int term_y = 46;
    int term_h = tate ? 218 : 140;
    int max_lines = tate ? 18 : 12;
    c_recessed_well(c, sx0, term_y, sw, term_h);

    const lounge_ring_t *ring = active_chat_ring(ui);
    int vis_idx[ONLINE_LOUNGE_MAX_MSGS];
    int vis_cnt = collect_visible_lounge_msgs(ui, ring, vis_idx);

    bool sel_joinable = false;
    if (vis_cnt == 0) {
        int cy = term_y + (term_h / 2) - 12;
        c_narrow_center(c, sx0, sw, cy,
                        on_room ? "#ROOM CHAT READY" : "SCANLINE #LOBBY IRC LOUNGE",
                        OP_GOLD, true);
        c_narrow_center(c, sx0, sw, cy + 12,
                        "A: TYPE (OSK) \xc2\xb7 X: QUICK-CHAT",
                        OP_DIM, false);
    } else {
        chat_wrap_row_t rows[CHAT_WRAP_MAX_ROWS];
        int total_rows = build_chat_wrap_rows(ui, ring, vis_idx, vis_cnt, tate, rows, NULL, NULL);

        int scroll = ui->chat_scroll;
        int max_scroll = total_rows > max_lines ? (total_rows - max_lines) : 0;
        if (scroll < 0) scroll = 0;
        if (scroll > max_scroll) scroll = max_scroll;

        int end_row = total_rows - scroll;
        int start_row = end_row - max_lines;
        if (start_row < 0) start_row = 0;

        int cur_sel = ui->chat_sel;
        if (cur_sel < 0) cur_sel = 0;
        if (cur_sel >= vis_cnt) cur_sel = vis_cnt - 1;

        int line_w = sw - 12;
        int bw = tate ? 30 : 38;
        int ly = term_y + 4;
        for (int r = start_row; r < end_row; r++) {
            const chat_wrap_row_t *wr = &rows[r];
            const lounge_msg_t *m = &ring->msgs[vis_idx[wr->msg_vis_idx]];
            bool is_sel = (ui->chat_focus_history && wr->msg_vis_idx == cur_sel);
            bool joinable = ((m->kind == LOUNGE_MSG_ROOM || m->kind == LOUNGE_MSG_INVITE) &&
                             m->room_id[0] != 0);
            if (is_sel) {
                sel_joinable = joinable;
                c_fill(c, sx0 + 2, ly - 1, sw - 4, 11, joinable ? OP_CYAN_BG : OP_SEL);
                c_fill(c, sx0 + 2, ly - 1, 2, 11, joinable ? OP_CYAN : OP_GOLD_HI);
            }

            lounge_msg_fmt_t fmt;
            format_lounge_msg_style(ui, m, is_sel, &fmt);

            char slice[ONLINE_LOUNGE_TEXT_MAX];
            size_t slen = wr->len;
            if (slen >= sizeof slice) slen = sizeof slice - 1;
            if (slen > 0) memcpy(slice, m->text + wr->offset, slen);
            slice[slen] = 0;

            if (wr->sub_line == 0) {
                int first_line_w = line_w;
                if (is_sel && joinable) {
                    c_micro_badge(c, sx1 - bw - 4, ly - 1, bw, 9,
                                  tate ? "JOIN" : "A:JOIN", OP_CYAN, OP_WHITE, OP_BG);
                    first_line_w -= (bw + 4);
                }
                int pw = c_narrow_width(fmt.pfx) + 2;
                c_narrow_clipped(c, sx0 + 5, ly, fmt.pfx, fmt.pfx_col, fmt.pfx_shadow, first_line_w);
                if (slice[0] && first_line_w - pw > 4) {
                    c_narrow_clipped(c, sx0 + 5 + pw, ly, slice, fmt.txt_col, is_sel, first_line_w - pw);
                }
            } else if (slice[0]) {
                int cont_w = line_w - CHAT_WRAP_CONT_INDENT;
                c_narrow_clipped(c, sx0 + 5 + CHAT_WRAP_CONT_INDENT, ly, slice, fmt.txt_col, is_sel, cont_w);
            }
            ly += 11;
        }
        /* Subtle scrollbar indicator when wrapped history overflows */
        if (total_rows > max_lines) {
            int track_h = term_h - 8;
            int thumb_h = (track_h * max_lines) / total_rows;
            if (thumb_h < 10) thumb_h = 10;
            int thumb_y = term_y + 4 + ((track_h - thumb_h) * (max_scroll - scroll)) / (max_scroll > 0 ? max_scroll : 1);
            c_fill(c, sx1 - 3, term_y + 4, 1, track_h, OP_SUBLINE);
            c_fill(c, sx1 - 3, thumb_y, 1, thumb_h, OP_GOLD);
        }
    }

    /* Input bar */
    int inp_y = tate ? 266 : 188;
    int inp_h = tate ? 20 : 19;
    draw_chat_input_bar(ui, c, sx0, inp_y, sw, inp_h, !ui->chat_focus_history);

    /* Footer */
    const char *keys[4] = { "A", "X", "2", "B" };
    const char *lbls[4] = {
        ui->chat_focus_history ? (sel_joinable ? "JOIN" : "INPUT") : "TYPE",
        "QUICK",
        "CHAN",
        ui->chat_focus_history ? "INPUT" : "BACK"
    };
    const int pcols[4] = {
        (ui->chat_focus_history && sel_joinable) ? OP_CYAN : OP_GOLD,
        OP_GOLD, OP_GOLD, OP_DIM
    };
    const int lcols[4] = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

/* ------------------------- Scanline Lounge: ONLINE Tab --------------------- */

static void draw_online_common(const online_ui_t *ui, online_canvas_t *c, bool tate)
{
    draw_header_tabs(ui, c);

    int sx0 = tate ? ONLINE_TATE_SAFE_X0 : ONLINE_SAFE_X0;
    int sx1 = tate ? ONLINE_TATE_SAFE_X1 : ONLINE_SAFE_X1;
    int sw  = sx1 - sx0;

    c_text8(c, sx0, 34, tate ? "ONLINE" : "ONLINE ROSTER", OP_GOLD, true, -1);
    char cnt_s[32];
    snprintf(cnt_s, sizeof cnt_s, "%d LIVE", ui->online_player_count);
    c_narrow_right(c, sx1, 36, cnt_s, ui->authenticated ? OP_GREEN_HI : OP_ORANGE, false);

    c_hline(c, sx0, 46, sw, OP_SUBLINE);
    c_narrow(c, sx0 + 4, 49, "PLAYER / ACTIVITY", OP_MUTED, false);
    if (!tate) c_narrow(c, sx1 - 92, 49, "REG", OP_MUTED, false);
    c_narrow_right(c, sx1 - 4, 49, "ACTION", OP_MUTED, false);
    c_hline(c, sx0, 57, sw, OP_SUBLINE);

    int total = ui->online_player_count;
    int vis = tate ? 5 : 4;
    int row_h = tate ? 35 : 28;
    int gap = tate ? 3 : 2;
    int cur_sel = ui->online_sel;
    if (cur_sel >= total) cur_sel = total > 0 ? total - 1 : 0;
    int cur_top = ui->online_top;
    if (cur_top > cur_sel) cur_top = cur_sel;

    const lounge_player_t *sel_pl = (total > 0) ? &ui->online_players[cur_sel] : NULL;

    if (total == 0) {
        c_bevel_box(c, sx0, 70, sw, tate ? 120 : 92, OP_CARD_HI, OP_CARD_LO,
                    OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        const char *hdr = ui->authenticated ? "NO OTHER PLAYERS YET" : "OFFLINE MODE";
        c_text8(c, sx0 + (sw - (int)strlen(hdr) * 8) / 2, 92, hdr, OP_GOLD, true, -1);
        c_narrow_center(c, sx0, sw, 114,
                        "ONLINE PLAYERS APPEAR HERE LIVE", OP_TEXT, false);
        c_narrow_center(c, sx0, sw, 128,
                        "1: FRIENDS/BLOCKS \xc2\xb7 -: PROFILE", OP_DIM, false);
    } else {
        int y = 60;
        for (int row = 0; row < vis && (cur_top + row) < total; row++) {
            int idx = cur_top + row;
            const lounge_player_t *pl = &ui->online_players[idx];
            bool is_sel = (idx == cur_sel);
            bool is_self = (ui->profile.tag[0] && !strcasecmp(pl->nick, ui->profile.tag));
            bool is_hosting = (!strcasecmp(pl->status, "hosting") && pl->room_id[0] != 0);
            bool is_match = !strcasecmp(pl->status, "in_match");
            bool is_muted = online_lounge_is_muted(&ui->mute_list, pl->nick);

            if (is_sel) {
                c_bevel_box(c, sx0, y, sw, row_h, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, sx0 + 1, y + 1, 2, row_h - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, sx0, y, sw, row_h, OP_CARD_HI, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }

            int nx = sx0 + 7;
            int nw = c_text8(c, nx, y + 4, pl->nick[0] ? pl->nick : "PLAYER",
                             is_sel ? OP_SELTXT : (is_self ? OP_GOLD : OP_TEXT),
                             true, tate ? 13 : 16);
            int bx = nx + nw + 4;
            if (is_self && bx + 26 <= sx1 - 60) {
                c_micro_badge(c, bx, y + 3, 24, 10, "YOU", OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);
                bx += 26;
            }
            if (is_muted && bx + 34 <= sx1 - 60) {
                c_micro_badge(c, bx, y + 3, 32, 10, "MUTE", OP_SELRED, OP_RED, OP_RED_HI);
            }

            char act_s[80];
            int act_col = is_sel ? OP_GOLD_HI : OP_DIM;
            if (is_hosting) {
                snprintf(act_s, sizeof act_s, "HOSTING: %s", pl->game[0] ? pl->game : "ROOM");
                act_col = is_sel ? OP_SELTXT : OP_CYAN;
            } else if (is_match) {
                snprintf(act_s, sizeof act_s, "IN MATCH: %s", pl->game[0] ? pl->game : "GAME");
                act_col = is_sel ? OP_GOLD_HI : OP_PURPLE;
            } else {
                strcpy(act_s, "IN LOBBY");
                act_col = is_sel ? OP_GOLD_HI : OP_GREEN_HI;
            }
            c_narrow_clipped(c, nx, y + (tate ? 19 : 16), act_s, act_col, is_sel,
                             tate ? (sw - 68) : (sw - 104));

            if (!tate) {
                const char *reg = pl->region[0] ? pl->region : "US-E";
                c_micro_badge(c, sx1 - 92, y + 8, 32, 11, reg, OP_BAND, OP_SUBLINE, OP_TEXT);
            } else {
                const char *reg = pl->region[0] ? pl->region : "US-E";
                c_narrow_right(c, sx1 - 6, y + 4, reg, OP_DIM, false);
            }

            if (is_hosting) {
                c_micro_badge(c, sx1 - 54, y + (tate ? 18 : 8), 48, 11, "JOIN",
                              OP_CYAN_BG, OP_CYAN, OP_WHITE);
            } else {
                c_micro_badge(c, sx1 - 54, y + (tate ? 18 : 8), 48, 11, "PING",
                              OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);
            }

            y += row_h + gap;
        }
    }

    int iy = tate ? 251 : 181;
    c_hline(c, sx0, iy, sw, OP_LINE);
    c_fill(c, sx0, iy + 1, sw, tate ? 36 : 25, OP_CARD);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_clipped(c, sx0 + 4, iy + 5, ui->toast,
                         ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, sw - 8);
        c_narrow_clipped(c, sx0 + 4, iy + 16, "1: FRIENDS/BLOCKS \xc2\xb7 -: PROFILE TAG",
                         OP_DIM, false, sw - 8);
    } else if (sel_pl) {
        bool is_hosting = (!strcasecmp(sel_pl->status, "hosting") && sel_pl->room_id[0] != 0);
        char l1[96];
        if (is_hosting)
            snprintf(l1, sizeof l1, "A: JOIN %s (%s)", sel_pl->nick, sel_pl->game[0] ? sel_pl->game : "ROOM");
        else
            snprintf(l1, sizeof l1, "A: QUICK-PING @%s IN #LOBBY", sel_pl->nick);
        c_narrow_clipped(c, sx0 + 4, iy + 5, l1, is_hosting ? OP_CYAN : OP_GOLD_HI, true, sw - 8);
        c_narrow_clipped(c, sx0 + 4, iy + 16, "1: FRIENDS/BLOCKS \xc2\xb7 -: PROFILE TAG",
                         OP_DIM, false, sw - 8);
    } else {
        c_narrow_clipped(c, sx0 + 4, iy + 5, "SCANLINE LOUNGE LIVE ROSTER", OP_TEXT, true, sw - 8);
        c_narrow_clipped(c, sx0 + 4, iy + 16, "1: FRIENDS/BLOCKS \xc2\xb7 -: PROFILE TAG", OP_DIM, false, sw - 8);
    }

    bool sel_host = (sel_pl && !strcasecmp(sel_pl->status, "hosting") && sel_pl->room_id[0] != 0);
    const char *keys[4] = { "A", "1", "-", "B" };
    const char *lbls[4] = { sel_host ? "JOIN" : "PING", "FRND", "PROF", "BACK" };
    const int pcols[4]  = { sel_host ? OP_CYAN : OP_GOLD, OP_GOLD, OP_GOLD, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

/* ------------------------- Quick-Chat Wheel Modal -------------------------- */

static void draw_quickchat_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    bool tate = c->rot90;
    int mx = tate ? 20 : 24;
    int my = tate ? 38 : 26;
    int mw = tate ? 200 : 272;
    int mh = tate ? 242 : 186;

    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);

    c_text8(c, mx + 10, my + 8, "QUICK CHAT", OP_GOLD, true, -1);
    c_micro_badge(c, mx + mw - 54, my + 6, 46, 11,
                  (ui->chat_on_room && ui->in_room) ? "#ROOM" : "#LOBBY",
                  (ui->chat_on_room && ui->in_room) ? OP_CYAN_BG : OP_SEL,
                  (ui->chat_on_room && ui->in_room) ? OP_CYAN : OP_GOLD,
                  OP_SELTXT);

    int total = ui->in_room ? 9 : 8;
    int sel = ui->quickchat_sel;
    if (sel < 0) sel = 0;
    if (sel >= total) sel = total - 1;

    int cy = my + 27;
    if (ui->in_room) {
        bool is_sel = (sel == 0);
        c_bevel_box(c, mx + 8, cy, mw - 16, 20,
                    is_sel ? OP_CYAN : OP_CYAN_BG,
                    is_sel ? OP_CYAN_BG : OP_MODAL,
                    is_sel ? OP_WHITE : OP_CYAN,
                    OP_WHITE, OP_SHADOW, false, 1);
        char inv[64];
        snprintf(inv, sizeof inv, "SEND ROOM INVITE: %.18s",
                 ui->active_room.title[0] ? ui->active_room.title : "MY ROOM");
        c_narrow_center(c, mx + 8, mw - 16, cy + 6, inv, is_sel ? OP_SELTXT : OP_CYAN, true);
        cy += 24;
    }

    if (tate) {
        int rh = ui->in_room ? 19 : 21;
        int gap = 2;
        for (int i = 0; i < 8; i++) {
            int idx = ui->in_room ? (i + 1) : i;
            bool is_sel = (sel == idx);
            c_bevel_box(c, mx + 8, cy, mw - 16, rh,
                        is_sel ? OP_SEL_HI : OP_BAND,
                        is_sel ? OP_SEL_LO : OP_CARD_LO,
                        is_sel ? OP_GOLD : OP_SUBLINE,
                        is_sel ? OP_GOLD_HI : OP_BAND_HI, OP_MODAL, false, 1);
            if (is_sel) c_fill(c, mx + 9, cy + 1, 2, rh - 2, OP_GOLD_HI);
            c_narrow_clipped(c, mx + 14, cy + (rh - 7) / 2, QUICKCHAT_ITEMS[i],
                             is_sel ? OP_SELTXT : OP_TEXT, is_sel, mw - 64);
            c_micro_badge(c, mx + mw - 44, cy + (rh - 10) / 2, 32, 10, QUICKCHAT_CATS[i],
                          OP_BAND_LO, is_sel ? OP_GOLD : OP_SUBLINE, is_sel ? OP_GOLD_HI : OP_MUTED);
            cy += rh + gap;
        }
    } else {
        int col_w = (mw - 22) / 2; /* 125px each */
        int rh = ui->in_room ? 25 : 30;
        int gap = 4;
        for (int i = 0; i < 8; i++) {
            int idx = ui->in_room ? (i + 1) : i;
            bool is_sel = (sel == idx);
            int col = i & 1;
            int row = i >> 1;
            int bx = mx + 8 + col * (col_w + 6);
            int by = cy + row * (rh + gap);
            c_bevel_box(c, bx, by, col_w, rh,
                        is_sel ? OP_SEL_HI : OP_BAND,
                        is_sel ? OP_SEL_LO : OP_CARD_LO,
                        is_sel ? OP_GOLD : OP_SUBLINE,
                        is_sel ? OP_GOLD_HI : OP_BAND_HI, OP_MODAL, false, 1);
            if (is_sel) c_fill(c, bx + 1, by + 1, 2, rh - 2, OP_GOLD_HI);
            c_narrow_clipped(c, bx + 6, by + 4, QUICKCHAT_ITEMS[i],
                             is_sel ? OP_SELTXT : OP_TEXT, is_sel, col_w - 10);
            c_narrow(c, bx + 6, by + rh - 10, QUICKCHAT_CATS[i],
                     is_sel ? OP_GOLD_HI : OP_MUTED, false);
        }
    }

    c_hline(c, mx + 8, my + mh - 18, mw - 16, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12,
                    tate ? "A:SEND   B:CANCEL" : "D-PAD: PICK    A: SEND NOW    B: CANCEL",
                    OP_GOLD, false);
}

/* ------------------------- 240p On-Screen Keyboard Modal ------------------- */

static void draw_osk_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    bool tate = c->rot90;
    int mx = tate ? 18 : 18;
    int my = tate ? 36 : 28;
    int mw = tate ? 202 : 282;
    int mh = tate ? 244 : 186;

    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 18, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 20, mw - 4, OP_LINE);

    c_text8(c, mx + 8, my + 7, tate ? "240P KEYBOARD" : "ON-SCREEN KEYBOARD", OP_GOLD, true, -1);
    c_micro_badge(c, mx + mw - 56, my + 5, 48, 11,
                  ui->osk_shift ? "SHIFT" : "LOWER",
                  ui->osk_shift ? OP_SEL : OP_BAND,
                  ui->osk_shift ? OP_GOLD : OP_SUBLINE,
                  ui->osk_shift ? OP_GOLD_HI : OP_DIM);

    /* Text preview well */
    int wy = my + 24;
    int wh = tate ? 22 : 18;
    c_recessed_well(c, mx + 8, wy, mw - 16, wh);
    int len = (int)strlen(ui->chat_input);
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d/120", len);
    int cw_s = c_narrow_width(cnt);
    c_narrow_right(c, mx + mw - 12, wy + (wh - 7) / 2, cnt, OP_MUTED, false);

    int max_tw = mw - 28 - cw_s;
    int start = 0;
    while (start < len && c_narrow_width(ui->chat_input + start) + 8 > max_tw) start++;
    c_narrow_clipped(c, mx + 12, wy + (wh - 7) / 2, ui->chat_input + start, OP_SELTXT, true, max_tw);
    if (((ui->frame / 20u) & 1u) == 0u) {
        int cx = mx + 12 + (len > start ? c_narrow_width(ui->chat_input + start) + 2 : 0);
        if (cx < mx + 12 + max_tw) c_fill(c, cx, wy + 4, 2, wh - 8, OP_GOLD_HI);
    }

    /* 5x10 Compact QWERTY Grid */
    int kw = tate ? 18 : 26;
    int kh = tate ? 26 : 21;
    int gap_x = 1;
    int gap_y = tate ? 4 : 3;
    int grid_w = 10 * kw + 9 * gap_x;
    int gx0 = mx + (mw - grid_w) / 2;
    int gy0 = wy + wh + (tate ? 8 : 6);

    for (int r = 0; r < 4; r++) {
        for (int col = 0; col < 10; col++) {
            bool sel = (ui->osk_r == r && ui->osk_c == col);
            int kx = gx0 + col * (kw + gap_x);
            int ky = gy0 + r * (kh + gap_y);
            const char *lbl = ui->osk_shift ? OSK_UPPER[r][col] : OSK_LOWER[r][col];
            c_bevel_box(c, kx, ky, kw, kh,
                        sel ? OP_SEL_HI : OP_BAND,
                        sel ? OP_SEL_LO : OP_CARD_LO,
                        sel ? OP_GOLD_HI : OP_SUBLINE,
                        sel ? OP_WHITE : OP_BAND_HI,
                        OP_MODAL, false, 1);
            if (tate) {
                c_narrow_center(c, kx, kw, ky + (kh - 7) / 2, lbl, sel ? OP_SELTXT : OP_TEXT, sel);
            } else {
                c_text8(c, kx + (kw - 8) / 2, ky + (kh - 8) / 2, lbl, sel ? OP_SELTXT : OP_TEXT, sel, 1);
            }
        }
    }

    /* Row 4: SHIFT (0-1), SPACE (2-5), DEL (6-7), SEND (8-9) */
    int ry = gy0 + 4 * (kh + gap_y);
    static const struct { int c0, span; const char *lbl; const char *tlbl; } acts[4] = {
        { 0, 2, "SHIFT", "SHFT" },
        { 2, 4, "SPACE", "SPACE" },
        { 6, 2, "DEL",   "DEL" },
        { 8, 2, "SEND",  "SEND" },
    };
    for (int a = 0; a < 4; a++) {
        int ax = gx0 + acts[a].c0 * (kw + gap_x);
        int aw = acts[a].span * kw + (acts[a].span - 1) * gap_x;
        bool sel = (ui->osk_r == 4 && ui->osk_c >= acts[a].c0 && ui->osk_c < acts[a].c0 + acts[a].span);
        int bg_t = (a == 3) ? (sel ? OP_GREEN : OP_GREEN_BG)
                 : (a == 0 && ui->osk_shift) ? OP_SEL_HI
                 : (sel ? OP_SEL_HI : OP_BAND);
        int bg_b = (a == 3) ? OP_GREEN_LO : (sel ? OP_SEL_LO : OP_CARD_LO);
        int bd   = (a == 3) ? (sel ? OP_WHITE : OP_GREEN)
                 : (sel ? OP_GOLD_HI : OP_LINE);
        c_bevel_box(c, ax, ry, aw, kh, bg_t, bg_b, bd,
                    sel ? OP_WHITE : OP_BAND_HI, OP_MODAL, false, 1);
        c_narrow_center(c, ax, aw, ry + (kh - 7) / 2,
                        tate ? acts[a].tlbl : acts[a].lbl,
                        sel ? OP_SELTXT : (a == 3 ? OP_GREEN_HI : OP_GOLD_HI), sel);
    }

    c_hline(c, mx + 8, my + mh - 18, mw - 16, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12,
                    tate ? "A:KEY -:DEL X:SHFT +:SEND" : "A:KEY  -:DEL  X:SHIFT  +:SEND  B:CLOSE",
                    OP_GOLD, false);
}

/* ------------------------- Friends / Blocks Tab ---------------------------- */

static void draw_friends_tate(const online_ui_t *ui, online_canvas_t *c)
{
    draw_header_tabs(ui, c);

    c_text8(c, 16, 35, ui->show_blocks ? "BLOCKED" : "FRIENDS", OP_GOLD, true, -1);
    int total = ui->show_blocks ? ui->social.block_count : ui->social.friend_count;
    char cnt_hdr[24];
    snprintf(cnt_hdr, sizeof cnt_hdr, "%d %s", total, ui->show_blocks ? "BLOCKED" : "FRIENDS");
    c_narrow_right(c, 224, 36, cnt_hdr, OP_GREEN, false);

    c_hline(c, 16, 47, 208, OP_SUBLINE);
    c_narrow(c, 20, 50, "PLAYER / ACTIVITY", OP_MUTED, false);
    c_narrow_right(c, 222, 50, "STATUS", OP_MUTED, false);
    c_hline(c, 16, 58, 208, OP_SUBLINE);

    if (total == 0) {
        c_bevel_box(c, 16, 74, 208, 110, OP_CARD_HI, OP_CARD_LO,
                    OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        const char *hdr = ui->show_blocks ? "NO BLOCKED" : "NO FRIENDS YET";
        c_text8(c, 16 + (208 - (int)strlen(hdr) * 8) / 2, 100, hdr, OP_GOLD, true, -1);
        c_narrow_center(c, 16, 208, 126,
                        ui->show_blocks ? "PRESS 1 FOR FRIENDS LIST"
                                        : "PRESS + TO ADD BY TAG#NNNN",
                        OP_DIM, false);
    } else {
        int y = 62;
        for (int row = 0; row < 5 && (ui->social_top + row) < total; row++) {
            int idx = ui->social_top + row;
            bool is_sel = (idx == ui->social_sel);
            if (is_sel) {
                c_bevel_box(c, 16, y, 208, 34, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, 17, y + 1, 2, 32, OP_GOLD_HI);
            } else {
                c_bevel_box(c, 16, y, 208, 34, OP_CARD_HI, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }
            if (!ui->show_blocks) {
                const online_friend_t *fr = &ui->social.friends[idx];
                c_text8(c, 22, y + 4, fr->handle, is_sel ? OP_SELTXT : OP_TEXT, true, 16);
                char sub[64];
                if (fr->room_code[0] && fr->title[0])
                    snprintf(sub, sizeof sub, "%.16s \xc2\xb7 %s", fr->title, fr->room_code);
                else
                    snprintf(sub, sizeof sub, "REGION: %s", online_region_label(fr->region));
                c_narrow_clipped(c, 22, y + 19, sub, is_sel ? OP_GOLD_HI : OP_DIM, is_sel, 140);

                bool is_on = !strcmp(fr->status, "online") || !strcmp(fr->status, "in_lobby") ||
                             !strcmp(fr->status, "in_game");
                const char *st = !strcmp(fr->status, "in_lobby") ? "LOBBY" :
                                 !strcmp(fr->status, "in_game")  ? "PLAYING" :
                                 !strcmp(fr->status, "online")   ? "ONLINE" : "OFFLINE";
                c_micro_badge(c, 172, y + 16, 46, 11, st,
                              is_on ? OP_GREEN_BG : OP_BAND,
                              is_on ? OP_GREEN : OP_SUBLINE,
                              is_on ? OP_GREEN_HI : OP_DIM);
            } else {
                const online_block_t *bl = &ui->social.blocks[idx];
                c_text8(c, 22, y + 4, bl->handle, is_sel ? OP_SELTXT : OP_TEXT, true, 16);
                c_narrow_clipped(c, 22, y + 19, "PRESS A TO UNBLOCK",
                                 is_sel ? OP_GOLD_HI : OP_MUTED, is_sel, 140);
                c_micro_badge(c, 172, y + 16, 46, 11, "BLOCKED", OP_SELRED, OP_RED, OP_RED_HI);
            }
            y += 37;
        }
    }

    c_hline(c, 16, 248, 208, OP_LINE);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_clipped(c, 18, 255, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 204);
    } else {
        c_narrow(c, 18, 255, "L/R SWITCH TABS \xc2\xb7 CACHED ON SD", OP_DIM, false);
    }
    c_narrow(c, 18, 268, "SYNCED WITH DEVICE ED25519 KEY", OP_MUTED, false);

    const char *keys[4] = { "A", "+", "1", "B" };
    const char *lbls[4] = { ui->show_blocks ? "UNBLK" : "JOIN", "ADD",
                            ui->show_blocks ? "FRND" : "BLK", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GOLD, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

static void draw_friends_screen(const online_ui_t *ui, online_canvas_t *c)
{
    if (c->rot90) {
        draw_friends_tate(ui, c);
        return;
    }
    draw_header_tabs(ui, c);

    c_text8(c, 16, 35, ui->show_blocks ? "BLOCKED LIST" : "FRIENDS", OP_GOLD, true, -1);
    c_micro_badge(c, ui->show_blocks ? 124 : 84, 34, ui->show_blocks ? 68 : 78, 10,
                  ui->show_blocks ? "BLOCKED" : "NES/SNES/GEN",
                  ui->show_blocks ? OP_SELRED : OP_AMBER_BG,
                  ui->show_blocks ? OP_RED : OP_LINE,
                  ui->show_blocks ? OP_RED_HI : OP_GOLD);

    int total = ui->show_blocks ? ui->social.block_count : ui->social.friend_count;
    char cnt_hdr[24];
    snprintf(cnt_hdr, sizeof cnt_hdr, "%d %s", total, ui->show_blocks ? "BLOCKED" : "FRIENDS");
    c_narrow_right(c, 304, 36, cnt_hdr, OP_GREEN, false);

    c_hline(c, 16, 47, 288, OP_SUBLINE);
    c_narrow(c, 22, 50, "PLAYER / ACTIVITY", OP_MUTED, false);
    c_narrow(c, 250, 50, "STATUS", OP_MUTED, false);
    c_hline(c, 16, 58, 288, OP_SUBLINE);

    if (total == 0) {
        c_bevel_box(c, 16, 70, 288, 86, OP_CARD_HI, OP_CARD_LO,
                    OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        c_text8(c, 64, 92, ui->show_blocks ? "NO BLOCKED PLAYERS" : "NO FRIENDS YET", OP_GOLD, true, -1);
        c_narrow_center(c, 16, 288, 114,
                        ui->show_blocks ? "PRESS 1 TO RETURN TO FRIENDS"
                                        : "PRESS + TO ADD A FRIEND BY TAG#NNNN",
                        OP_DIM, false);
    } else {
        int y = 61;
        for (int row = 0; row < 4 && (ui->social_top + row) < total; row++) {
            int idx = ui->social_top + row;
            bool is_sel = (idx == ui->social_sel);
            if (is_sel) {
                c_bevel_box(c, 16, y, 288, 27, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, 17, y + 1, 2, 25, OP_GOLD_HI);
            } else {
                c_bevel_box(c, 16, y, 288, 27, OP_CARD_HI, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }
            if (!ui->show_blocks) {
                const online_friend_t *fr = &ui->social.friends[idx];
                c_text8(c, 23, y + 4, fr->handle, is_sel ? OP_SELTXT : OP_TEXT, true, 20);
                char sub[64];
                if (fr->room_code[0] && fr->title[0])
                    snprintf(sub, sizeof sub, "%s \xc2\xb7 CODE %s", fr->title, fr->room_code);
                else
                    snprintf(sub, sizeof sub, "REGION: %s \xc2\xb7 FCEUGX", online_region_label(fr->region));
                c_narrow_clipped(c, 23, y + 16, sub, is_sel ? OP_GOLD_HI : OP_DIM, is_sel, 210);

                bool is_on = !strcmp(fr->status, "online") || !strcmp(fr->status, "in_lobby") ||
                             !strcmp(fr->status, "in_game");
                const char *st = !strcmp(fr->status, "in_lobby") ? "LOBBY" :
                                 !strcmp(fr->status, "in_game")  ? "PLAYING" :
                                 !strcmp(fr->status, "online")   ? "ONLINE" : "OFFLINE";
                c_micro_badge(c, 248, y + 8, 50, 11, st,
                              is_on ? OP_GREEN_BG : OP_BAND,
                              is_on ? OP_GREEN : OP_SUBLINE,
                              is_on ? OP_GREEN_HI : OP_DIM);
            } else {
                const online_block_t *bl = &ui->social.blocks[idx];
                c_text8(c, 23, y + 4, bl->handle, is_sel ? OP_SELTXT : OP_TEXT, true, 20);
                c_narrow(c, 23, y + 16, "ROOMS HIDDEN \xc2\xb7 PRESS A TO UNBLOCK",
                         is_sel ? OP_GOLD_HI : OP_MUTED, is_sel);
                c_micro_badge(c, 248, y + 8, 50, 11, "BLOCKED", OP_SELRED, OP_RED, OP_RED_HI);
            }
            y += 30;
        }
    }

    c_hline(c, 16, 181, 288, OP_LINE);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_clipped(c, 18, 186, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 280);
    } else {
        c_narrow(c, 18, 186, "L/R SWITCH TABS \xc2\xb7 CACHED ON SD FOR FAST SYNC", OP_DIM, false);
    }
    c_narrow(c, 18, 196, "FRIENDS & BLOCKS SYNCED WITH DEVICE ED25519 KEY", OP_MUTED, false);

    const char *keys[4] = { "A", "+", "1", "B" };
    const char *lbls[4] = { ui->show_blocks ? "UNBLK" : "JOIN", "ADD",
                            ui->show_blocks ? "FRND" : "BLK", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GOLD, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

/* --------------------- Screen 2: Waiting Room ------------------------------ */

static void draw_waiting_room_tate(const online_ui_t *ui, online_canvas_t *c)
{
    const online_room_detail_t *rm = &ui->active_room;
    c_header_band(c);

    c_draw_crt_logo_mini(c, 16, 18);
    c_text8(c, 36, 19, "TATE ROOM", OP_GOLD, true, 9);

    char code_lbl[16];
    snprintf(code_lbl, sizeof code_lbl, "CODE:%s", rm->code[0] ? rm->code : "----");
    c_micro_badge(c, 114, 17, 61, 11, code_lbl, OP_SEL, OP_GOLD, OP_SELTXT);

    bool is_priv = !strcasecmp(rm->visibility, "private");
    c_micro_badge(c, 178, 17, 46, 11, is_priv ? "PRIVATE" : "PUBLIC",
                  is_priv ? OP_AMBER_BG : OP_GREEN_BG,
                  is_priv ? OP_GOLD : OP_GREEN,
                  is_priv ? OP_GOLD_HI : OP_GREEN_HI);

    const char *eng_lbl = rm->engine[0] ? online_engine_short_label(rm->engine) : "FBA2012";

    /* Game Banner Card (x=16..224, y=34..95) */
    c_bevel_box(c, 16, 34, 208, 61, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, false, 1);
    c_draw_arcade_cab(c, 22, 41, true);

    c_text8(c, 54, 40, rm->title[0] ? rm->title : "TATE ARCADE", OP_SELTXT, true, 20);
    c_micro_badge(c, 54, 52, 29, 10, "TATE", OP_CYAN_BG, OP_CYAN, OP_WHITE);
    int ew = c_narrow_width(eng_lbl) + 8;
    if (ew < 32) ew = 32;
    if (ew > 56) ew = 56;
    c_micro_badge(c, 86, 52, ew, 10, eng_lbl, OP_BAND, OP_LINE, OP_GOLD_HI);
    c_micro_badge(c, 86 + ew + 3, 52, 34, 10, "240P", OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);

    c_narrow_clipped(c, 54, 65,
                     ui->active_rom_path[0] ? ui->active_rom_path : "SD:/ROMS/ARCADE/TATE",
                     OP_MUTED, false, 164);

    /* Full-width ROM verification bar (x=22..218, y=76..90) */
    if (ui->rom_verified) {
        c_bevel_box(c, 22, 76, 196, 14, OP_GREEN_BG, OP_GREEN_LO,
                    OP_GREEN, OP_GREEN_HI, OP_GREEN_LO, false, 1);
        c_draw_check(c, 29, 79, OP_GREEN_HI);
        c_narrow(c, 42, 80, "ROM MATCH \xc2\xb7 SHA-256 VERIFIED", OP_GREEN_HI, true);
    } else {
        c_bevel_box(c, 22, 76, 196, 14, OP_SELRED, OP_MODAL,
                    OP_RED, OP_RED_HI, OP_SELRED, false, 1);
        c_narrow_center(c, 22, 196, 80, "NO ROM \xc2\xb7 SHA-256 MISMATCH", OP_RED_HI, true);
    }

    /* Locate P1 & P2 */
    const online_room_player_t *p1 = NULL, *p2 = NULL;
    for (int i = 0; i < rm->player_count; i++) {
        if (rm->players[i].slot == 0) p1 = &rm->players[i];
        else if (rm->players[i].slot == 1) p2 = &rm->players[i];
    }
    bool local_is_host = (p1 && !strcmp(p1->player_id, ui->profile.player_id));
    bool both_ready = (p1 && p2 && p1->ready && p2->ready);

    /* Stacked Player 1 Card (x=16..224, y=102..164) */
    c_card_frame(c, 16, 102, 208, 62, "PLAYER 1", OP_GOLD, OP_GOLD);
    if (p1) {
        c_draw_avatar(c, 23, 112, 20, p1->color, p1->icon);
        const char *p1_name = (strlen(p1->handle) <= 14) ? p1->handle : p1->tag;
        c_text8(c, 48, 112, p1_name, OP_SELTXT, true, 14);
        c_micro_badge(c, 48, 123, 34, 10, "HOST", OP_SEL, OP_GOLD, OP_GOLD_HI);
        c_narrow(c, 86, 125, online_region_label(p1->region), OP_DIM, false);

        c_micro_badge(c, 174, 112, 43, 11, p1->ready ? "READY" : "WAIT",
                      p1->ready ? OP_GREEN_BG : OP_AMBER_BG,
                      p1->ready ? OP_GREEN : OP_GOLD,
                      p1->ready ? OP_GREEN_HI : OP_GOLD_HI);

        c_hline(c, 22, 138, 196, OP_SUBLINE);
        c_narrow(c, 23, 145, "PING", OP_MUTED, false);
        if (local_is_host) {
            c_narrow(c, 52, 145, "0MS \xc2\xb7 LOCAL", OP_GREEN_HI, false);
        } else {
            int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 24;
            if (ms > 999) ms = 999;
            char ps[16];
            snprintf(ps, sizeof ps, "%dMS", ms);
            c_draw_signal_bars(c, 52, 145, ping_bars(ms), ping_color(ms));
            c_narrow(c, 62, 145, ps, ping_color(ms), false);
        }
        char pad1[24];
        snprintf(pad1, sizeof pad1, "%s \xc2\xb7 P1", local_is_host ? ui->pad_label : "REMOTE");
        c_narrow_right(c, 217, 145, pad1, OP_TEXT, false);
    }

    /* Stacked Player 2 Card (x=16..224, y=172..234) */
    c_card_frame(c, 16, 172, 208, 62, "PLAYER 2", p2 ? OP_GREEN : OP_LINE, p2 ? OP_GREEN_HI : OP_DIM);
    if (p2) {
        c_draw_avatar(c, 23, 182, 20, p2->color, p2->icon);
        c_text8(c, 48, 182, p2->tag[0] ? p2->tag : p2->handle, OP_SELTXT, true, 14);
        char p2sub[32];
        snprintf(p2sub, sizeof p2sub, "#%s \xc2\xb7 %s",
                 p2->discriminator[0] ? p2->discriminator : "0000",
                 online_region_label(p2->region));
        c_narrow_clipped(c, 48, 194, p2sub, OP_DIM, false, 120);

        c_micro_badge(c, 174, 182, 43, 11, p2->ready ? "READY" : "WAIT",
                      p2->ready ? OP_GREEN_BG : OP_AMBER_BG,
                      p2->ready ? OP_GREEN : OP_GOLD,
                      p2->ready ? OP_GREEN_HI : OP_GOLD_HI);

        c_hline(c, 22, 208, 196, OP_SUBLINE);
        c_narrow(c, 23, 215, "PING", OP_MUTED, false);
        if (!local_is_host) {
            c_narrow(c, 52, 215, "0MS \xc2\xb7 LOCAL", OP_GREEN_HI, false);
        } else {
            int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 24;
            if (ms > 999) ms = 999;
            char ps[16];
            snprintf(ps, sizeof ps, "%dMS", ms);
            c_draw_signal_bars(c, 52, 215, ping_bars(ms), ping_color(ms));
            c_narrow(c, 62, 215, ps, ping_color(ms), false);
        }
        char pad2[24];
        snprintf(pad2, sizeof pad2, "%s \xc2\xb7 P2", !local_is_host ? ui->pad_label : "GC PAD");
        c_narrow_right(c, 217, 215, pad2, OP_TEXT, false);
    } else {
        c_narrow_center(c, 16, 208, 186, "WAITING FOR PLAYER 2", OP_DIM, false);
        c_hline(c, 32, 198, 176, OP_SUBLINE);
        c_narrow_center(c, 16, 208, 204, "SHARE TATE ROOM CODE:", OP_MUTED, false);
        c_text8(c, 104, 216, rm->code[0] ? rm->code : "----", OP_GOLD_HI, true, 4);
    }

    /* Telemetry & Ready Status Card (x=16..224, y=241..284) */
    c_bevel_box(c, 16, 241, 208, 43, OP_BAND, OP_MODAL,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, false, 1);
    c_fill(c, 23, 248, 4, 4, OP_GREEN);
    char rel_s[32], mode_s[24];
    snprintf(rel_s, sizeof rel_s, "RELAY: %s", online_region_label(online_region_from_code(rm->region)));
    c_narrow(c, 31, 246, rel_s, OP_TEXT, true);
    snprintf(mode_s, sizeof mode_s, "%s %dF",
             !strcasecmp(rm->mode, "rollback") ? "ROLLBACK" : "LOCKSTEP", rm->delay);
    c_narrow_right(c, 217, 246, mode_s, OP_GOLD, true);

    c_narrow(c, 23, 257, "240P TATE CRT \xc2\xb7 60HZ", OP_CYAN, false);
    c_narrow_right(c, 217, 257, eng_lbl, OP_GREEN_HI, false);
    c_hline(c, 22, 267, 196, OP_SUBLINE);

    const char *status_line = "PRESS A TO READY UP \xc2\xb7 SHA-256";
    if (ui->toast_timer > 0 && ui->toast[0]) status_line = ui->toast;
    else if (both_ready) status_line = "ALL READY \xc2\xb7 PRESS A TO START";
    else if (!p2) status_line = "ROOM OPEN \xc2\xb7 READY WHILE WAITING";
    c_narrow_center(c, 16, 208, 272, status_line, OP_GOLD, false);

    bool local_ready = local_is_host ? (p1 && p1->ready) : (p2 && p2->ready);
    const char *a_lbl = both_ready ? "START" : (local_ready ? "WAIT" : "READY");
    const char *keys[3] = { "A", "2", "B" };
    const char *lbls[3] = { a_lbl, "KICK", "LEAVE" };
    const int pcols[3]  = { both_ready || local_ready ? OP_GREEN : OP_GOLD,
                            (local_is_host && p2) ? OP_GOLD : OP_DIM, OP_DIM };
    const int lcols[3]  = { OP_SELTXT, (local_is_host && p2) ? OP_TEXT : OP_MUTED, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 3);
}

static void draw_waiting_room(const online_ui_t *ui, online_canvas_t *c)
{
    if (c->rot90) {
        draw_waiting_room_tate(ui, c);
        return;
    }
    const online_room_detail_t *rm = &ui->active_room;
    c_header_band(c);

    c_draw_crt_logo_mini(c, 16, 18);
    c_text8(c, 38, 19, "WAITING ROOM", OP_GOLD, true, -1);

    char code_lbl[16];
    snprintf(code_lbl, sizeof code_lbl, "CODE: %s", rm->code[0] ? rm->code : "----");
    c_micro_badge(c, 191, 17, 65, 11, code_lbl, OP_SEL, OP_GOLD, OP_SELTXT);

    bool is_priv = !strcasecmp(rm->visibility, "private");
    c_micro_badge(c, 260, 17, 44, 11, is_priv ? "PRIVATE" : "PUBLIC",
                  is_priv ? OP_AMBER_BG : OP_GREEN_BG,
                  is_priv ? OP_GOLD : OP_GREEN,
                  is_priv ? OP_GOLD_HI : OP_GREEN_HI);

    /* Game Banner Card (x=16..304, y=34..76) */
    bool is_snes = !strcasecmp(rm->system, "snes");
    bool is_gen  = !strcasecmp(rm->system, "genesis");
    bool is_arc  = !strcasecmp(rm->system, "arcade");
    bool is_tate = !strcasecmp(rm->system, "tate");
    const char *eng_lbl = rm->engine[0] ? online_engine_short_label(rm->engine)
                          : (is_gen ? "GENPLUS-GX"
                            : (is_snes ? "SNES9XGX"
                              : ((is_arc || is_tate) ? "FBA2012" : "FCEUGX")));
    c_bevel_box(c, 16, 34, 288, 42, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, false, 1);
    if (is_arc || is_tate) c_draw_arcade_cab(c, 22, 41, is_tate);
    else if (is_gen) c_draw_genesis_cart(c, 22, 41);
    else if (is_snes) c_draw_snes_cart(c, 22, 41);
    else c_draw_nes_cart(c, 22, 40);

    int max_t = (is_snes || is_tate) ? (rm->is_modded ? 9 : 11) : (rm->is_modded ? 10 : 12);
    int tw = c_text8(c, 56, 40,
                     rm->title[0] ? rm->title
                                  : (is_tate ? "TATE ARCADE"
                                    : (is_arc ? "ARCADE GAME"
                                      : (is_gen ? "GENESIS GAME"
                                        : (is_snes ? "SNES GAME" : "NES GAME")))),
                     OP_SELTXT, true, max_t);
    int bx = 56 + tw + 5;
    if (is_tate) {
        if (bx + 27 <= 188) {
            c_micro_badge(c, bx, 39, 27, 10, "TATE", OP_CYAN_BG, OP_CYAN, OP_WHITE);
            bx += 30;
        }
    } else if (is_arc) {
        if (bx + 21 <= 188) {
            c_micro_badge(c, bx, 39, 21, 10, "ARC", OP_AMBER_BG, OP_ORANGE, OP_WHITE);
            bx += 24;
        }
    } else if (is_gen) {
        if (bx + 21 <= 188) {
            c_micro_badge(c, bx, 39, 21, 10, "GEN", OP_BLUE_BG, OP_BLUE, OP_WHITE);
            bx += 24;
        }
    } else if (is_snes) {
        if (bx + 27 <= 188) {
            c_micro_badge(c, bx, 39, 27, 10, "SNES", OP_BLUE_BG, OP_PURPLE, OP_WHITE);
            bx += 30;
        }
    } else if (bx + 21 <= 188) {
        c_micro_badge(c, bx, 39, 21, 10, !strcasecmp(rm->system, "fds") ? "FDS" : "NES",
                      OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);
        bx += 24;
    }
    if (rm->is_modded && bx + 25 <= 188) {
        c_micro_badge(c, bx, 39, 25, 10, "MOD", OP_BLUE_BG, OP_PURPLE, OP_WHITE);
    } else if (!rm->is_modded) {
        int ew = c_narrow_width(eng_lbl) + 8;
        if (ew < 30) ew = 30;
        if (bx + ew <= 188) {
            c_micro_badge(c, bx, 39, ew, 10, eng_lbl, OP_BAND, OP_LINE, OP_TEXT);
        }
    }

    char wsub[48];
    if (is_tate) {
        snprintf(wsub, sizeof wsub, "2P \xc2\xb7 %s \xc2\xb7 TATE 240P", eng_lbl);
    } else {
        snprintf(wsub, sizeof wsub, "2P \xc2\xb7 %s \xc2\xb7 %s",
                 eng_lbl,
                 !strcasecmp(rm->video_timing, "pal") ? "PAL 50HZ" : "NTSC 60HZ");
    }
    c_narrow_clipped(c, 56, 53, wsub, OP_GOLD, false, 132);
    if (rm->is_modded && rm->patch.present && rm->patch.name[0]) {
        char pinfo[104], kbs[20];
        format_patch_kb(rm->patch.size, kbs, sizeof kbs);
        snprintf(pinfo, sizeof pinfo, "MOD: %.40s (%s)", rm->patch.name, kbs);
        c_narrow_clipped(c, 56, 63, pinfo, OP_CYAN, false, 132);
    } else {
        c_narrow_clipped(c, 56, 63,
                         ui->active_rom_path[0]
                             ? ui->active_rom_path
                             : (is_tate ? "SD:/ROMS/ARCADE/TATE"
                               : (is_arc ? "SD:/ROMS/ARCADE"
                                 : (is_gen ? "SD:/GENPLUS/ROMS"
                                   : (is_snes ? "SD:/SNES9XGX/ROMS" : "SD:/FCEUGX/ROMS/NES")))),
                         OP_MUTED, false, 130);
    }

    /* ROM SHA-256 VERIFIED box (x=192..298, y=40..70) */
    if (ui->rom_verified) {
        c_bevel_box(c, 192, 40, 106, 30, OP_GREEN_BG, OP_GREEN_LO,
                    OP_GREEN, OP_GREEN_HI, OP_GREEN_LO, false, 1);
        c_draw_check(c, 200, 45, OP_GREEN_HI);
        c_text8(c, 212, 45, rm->is_modded ? "MOD MATCH" : "ROM MATCH", OP_GREEN_HI, true, -1);
        c_narrow_center(c, 192, 106, 58, "SHA-256 VERIFIED", OP_TEXT, true);
    } else if (rm->is_modded && ui->base_rom_verified) {
        c_bevel_box(c, 192, 40, 106, 30, OP_CYAN_BG, OP_MODAL,
                    OP_CYAN, OP_WHITE, OP_CYAN_BG, false, 1);
        c_text8(c, 202, 45, "BASE MATCH", OP_CYAN, true, -1);
        c_narrow_center(c, 192, 106, 58, "HOST PATCH READY", OP_TEXT, true);
    } else {
        c_bevel_box(c, 192, 40, 106, 30, OP_SELRED, OP_MODAL,
                    OP_RED, OP_RED_HI, OP_SELRED, false, 1);
        c_text8(c, 202, 45, "NO ROM", OP_RED_HI, true, -1);
        c_narrow_center(c, 192, 106, 58, "SHA-256 MISMATCH", OP_TEXT, true);
    }

    /* Locate P1 (slot 0) and P2 (slot 1) */
    const online_room_player_t *p1 = NULL, *p2 = NULL;
    for (int i = 0; i < rm->player_count; i++) {
        if (rm->players[i].slot == 0) p1 = &rm->players[i];
        else if (rm->players[i].slot == 1) p2 = &rm->players[i];
    }
    bool local_is_host = (p1 && !strcmp(p1->player_id, ui->profile.player_id));
    bool both_ready = (p1 && p2 && p1->ready && p2->ready);

    /* P1 Card (x=16..156, y=83..164) */
    c_card_frame(c, 16, 83, 140, 81, "PLAYER 1", OP_GOLD, OP_GOLD);
    if (p1) {
        c_draw_avatar(c, 23, 93, 18, p1->color, p1->icon);
        const char *p1_name = (strlen(p1->handle) <= 13) ? p1->handle : p1->tag;
        c_text8(c, 46, 94, p1_name, OP_SELTXT, true, 13);
        c_micro_badge(c, 46, 105, 34, 10, "HOST", OP_SEL, OP_GOLD, OP_GOLD_HI);
        c_narrow(c, 85, 107, online_region_label(p1->region), OP_DIM, false);
        c_hline(c, 22, 120, 128, OP_SUBLINE);

        c_narrow(c, 23, 127, "STATUS", OP_MUTED, false);
        c_micro_badge(c, 107, 125, 42, 10, p1->ready ? "READY" : "WAIT",
                      p1->ready ? OP_GREEN_BG : OP_AMBER_BG,
                      p1->ready ? OP_GREEN : OP_GOLD,
                      p1->ready ? OP_GREEN_HI : OP_GOLD_HI);
        c_narrow(c, 23, 140, "PING", OP_MUTED, false);
        if (local_is_host) {
            c_narrow_right(c, 149, 140, "0MS \xc2\xb7 LOCAL", OP_GREEN_HI, false);
        } else {
            int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 24;
            if (ms > 999) ms = 999;
            char ps[16];
            snprintf(ps, sizeof ps, "%dMS", ms);
            c_draw_signal_bars(c, 114, 140, ping_bars(ms), ping_color(ms));
            c_narrow_right(c, 149, 140, ps, ping_color(ms), false);
        }
        c_narrow(c, 23, 152, "PAD", OP_MUTED, false);
        char pad1[24];
        snprintf(pad1, sizeof pad1, "%s \xc2\xb7 P1", local_is_host ? ui->pad_label : "REMOTE");
        c_narrow_right(c, 149, 152, pad1, OP_TEXT, false);
    }

    /* P2 Card (x=164..304, y=83..164) */
    c_card_frame(c, 164, 83, 140, 81, "PLAYER 2", p2 ? OP_GREEN : OP_LINE, p2 ? OP_GREEN_HI : OP_DIM);
    if (p2) {
        c_draw_avatar(c, 171, 93, 18, p2->color, p2->icon);
        c_text8(c, 194, 94, p2->tag[0] ? p2->tag : p2->handle, OP_SELTXT, true, 13);
        char p2sub[32];
        snprintf(p2sub, sizeof p2sub, "#%s \xc2\xb7 %s",
                 p2->discriminator[0] ? p2->discriminator : "0000",
                 online_region_label(p2->region));
        c_narrow_clipped(c, 194, 106, p2sub, OP_DIM, false, 104);
        c_hline(c, 170, 120, 128, OP_SUBLINE);

        c_narrow(c, 171, 127, "STATUS", OP_MUTED, false);
        c_micro_badge(c, 255, 125, 42, 10, p2->ready ? "READY" : "WAIT",
                      p2->ready ? OP_GREEN_BG : OP_AMBER_BG,
                      p2->ready ? OP_GREEN : OP_GOLD,
                      p2->ready ? OP_GREEN_HI : OP_GOLD_HI);
        c_narrow(c, 171, 140, "PING", OP_MUTED, false);
        if (!local_is_host) {
            c_narrow_right(c, 297, 140, "0MS \xc2\xb7 LOCAL", OP_GREEN_HI, false);
        } else {
            int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 24;
            if (ms > 999) ms = 999;
            char ps[16];
            snprintf(ps, sizeof ps, "%dMS", ms);
            c_draw_signal_bars(c, 262, 140, ping_bars(ms), ping_color(ms));
            c_narrow_right(c, 297, 140, ps, ping_color(ms), false);
        }
        c_narrow(c, 171, 152, "PAD", OP_MUTED, false);
        char pad2[24];
        snprintf(pad2, sizeof pad2, "%s \xc2\xb7 P2", !local_is_host ? ui->pad_label : "GC PAD");
        c_narrow_right(c, 297, 152, pad2, OP_TEXT, false);
    } else {
        c_narrow_center(c, 164, 140, 106, "WAITING FOR PLAYER 2", OP_DIM, false);
        c_hline(c, 178, 120, 112, OP_SUBLINE);
        c_narrow_center(c, 164, 140, 129, "SHARE ROOM CODE:", OP_MUTED, false);
        c_text8(c, 218, 142, rm->code[0] ? rm->code : "----", OP_GOLD_HI, true, 4);
    }

    /* Telemetry Bar (x=16..304, y=170..203) */
    c_bevel_box(c, 16, 170, 288, 33, OP_BAND, OP_MODAL,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, false, 1);
    c_fill(c, 23, 177, 4, 4, OP_GREEN);
    char rel_s[32], mode_s[24];
    snprintf(rel_s, sizeof rel_s, "RELAY: %s", online_region_label(online_region_from_code(rm->region)));
    c_narrow(c, 31, 175, rel_s, OP_TEXT, true);
    c_vline(c, 122, 174, 9, OP_SUBLINE);
    snprintf(mode_s, sizeof mode_s, "%s %dF",
             !strcasecmp(rm->mode, "rollback") ? "ROLLBACK" : "LOCKSTEP", rm->delay);
    c_narrow(c, 128, 175, mode_s, OP_GOLD, true);
    c_vline(c, 200, 174, 9, OP_SUBLINE);
    c_narrow(c, 206, 175, "240P NTSC", OP_GREEN_HI, true);
    c_narrow_right(c, 297, 175, "60HZ", OP_GOLD, false);
    c_hline(c, 22, 187, 276, OP_SUBLINE);

    const char *status_line = "PRESS A TO READY UP \xc2\xb7 SHA-256 LOCKED";
    if (ui->toast_timer > 0 && ui->toast[0]) status_line = ui->toast;
    else if (both_ready) status_line = "ALL PLAYERS READY \xc2\xb7 PRESS A TO START MATCH";
    else if (!p2) status_line = "ROOM OPEN \xc2\xb7 PRESS A TO READY WHILE WAITING";
    c_narrow_center(c, 16, 288, 192, status_line, OP_GOLD, false);

    /* Footer: [A] START/READY  [2] KICK  [B] LEAVE */
    bool local_ready = local_is_host ? (p1 && p1->ready) : (p2 && p2->ready);
    const char *a_lbl = both_ready ? "START" : (local_ready ? "WAIT" : "READY");
    const char *keys[3] = { "A", "2", "B" };
    const char *lbls[3] = { a_lbl, "KICK", "LEAVE" };
    const int pcols[3]  = { both_ready || local_ready ? OP_GREEN : OP_GOLD,
                            (local_is_host && p2) ? OP_GOLD : OP_DIM, OP_DIM };
    const int lcols[3]  = { OP_SELTXT, (local_is_host && p2) ? OP_TEXT : OP_MUTED, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 3);
}

/* --------------------- Screen 3: Arcade Gamer Tag Setup -------------------- */

static const char *const TAG_GRID[5][8] = {
    { "A", "B", "C", "D", "E", "F", "G", "H" },
    { "I", "J", "K", "L", "M", "N", "O", "P" },
    { "Q", "R", "S", "T", "U", "V", "W", "X" },
    { "Y", "Z", "0", "1", "2", "3", "4", "5" },
    { "6", "7", "8", "9", "_", "-", "DEL", "OK" },
};

static void draw_tag_setup_tate(const online_ui_t *ui, online_canvas_t *c)
{
    c_header_band(c);
    c_draw_crt_logo_mini(c, 16, 18);
    c_text8(c, 36, 19, "TAG SETUP", OP_GOLD, true, 12);
    c_pill(c, 174, 17, 50, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
    c_narrow_center(c, 174, 50, 19, "PROFILE", OP_SELTXT, true);

    /* Name Input Box (x=16..224, y=34..64) */
    c_bevel_box(c, 16, 34, 208, 30, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, false, 1);
    c_narrow(c, 22, 37, "ARCADE TAG", OP_GOLD, false);
    char cnt[24];
    int tlen = (int)strlen(ui->edit_tag);
    if (tlen > ONLINE_TAG_MAX) tlen = ONLINE_TAG_MAX;
    snprintf(cnt, sizeof cnt, "%d/%d CHARS", tlen, ONLINE_TAG_MAX);
    c_narrow_right(c, 218, 37, cnt, OP_MUTED, false);

    c_recessed_well(c, 21, 46, 198, 14);
    int lx = 26;
    for (int i = 0; i < tlen && i < ONLINE_TAG_MAX; i++) {
        char chs[2] = { ui->edit_tag[i], 0 };
        c_text8(c, lx, 49, chs, OP_SELTXT, true, 1);
        lx += 9;
    }
    if (tlen < ONLINE_TAG_MAX && ((ui->frame / 20u) & 1u) == 0u) {
        c_fill_rgb(c, lx, 49, 7, 6, 0x36, 0x2a, 0x1a);
        c_fill(c, lx, 56, 7, 2, OP_GOLD_HI);
    }
    char disc[10];
    snprintf(disc, sizeof disc, "#%s", ui->profile.discriminator[0] ? ui->profile.discriminator : "0000");
    c_text8_right(c, 214, 49, disc, OP_MUTED, false);

    /* 8x5 Arcade Character Grid (x=16..224, y=68..172) */
    c_bevel_box(c, 16, 68, 208, 104, OP_CARD, OP_MODAL,
                ui->tag_focus == ONLINE_TAG_FOCUS_GRID ? OP_LINE : OP_SUBLINE,
                OP_LINE_HI, OP_LINE_LO, false, 1);

    const int kw = 23, kh = 18, gx0 = 21, gy0 = 73, step_x = 25, step_y = 19;
    for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 8; col++) {
            int bx = gx0 + col * step_x;
            int by = gy0 + r * step_y;
            const char *key = TAG_GRID[r][col];
            bool is_sel = (ui->tag_focus == ONLINE_TAG_FOCUS_GRID && r == ui->grid_r && col == ui->grid_c);
            bool is_del = !strcmp(key, "DEL");
            bool is_ok  = !strcmp(key, "OK");

            if (is_sel) {
                c_fill(c, bx, by, kw, kh, OP_GOLD_HI);
                if (is_ok)
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_GREEN, OP_GREEN_BG);
                else if (is_del)
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_SELRED_HI, OP_SELRED);
                else
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_SEL_HI, OP_SEL_LO);
                if (strlen(key) == 1)
                    c_text8(c, bx + (kw - 8) / 2, by + 5, key, OP_SELTXT, true, 1);
                else
                    c_narrow_center(c, bx, kw, by + 5, key, OP_SELTXT, true);
            } else if (is_del) {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_SELRED_HI, OP_SELRED);
                c_hline(c, bx, by, kw, OP_RED);
                c_narrow_center(c, bx, kw, by + 5, key, OP_SELTXT, false);
            } else if (is_ok) {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_GREEN, OP_GREEN_BG);
                c_hline(c, bx, by, kw, OP_GREEN_HI);
                c_narrow_center(c, bx, kw, by + 5, key, OP_SELTXT, true);
            } else {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_BAND_HI, OP_BAND_LO);
                c_hline(c, bx, by, kw, OP_SUBLINE);
                c_vline(c, bx, by, kh - 2, OP_SUBLINE);
                c_text8(c, bx + (kw - 8) / 2, by + 5, key, OP_TEXT, true, 1);
            }
        }
    }

    /* Stacked BADGE Card (x=16..224, y=178..224) */
    bool badge_foc = (ui->tag_focus == ONLINE_TAG_FOCUS_COLOR || ui->tag_focus == ONLINE_TAG_FOCUS_ICON);
    c_card_frame(c, 16, 178, 208, 46, "BADGE", badge_foc ? OP_GOLD : OP_LINE, OP_GOLD);
    c_draw_avatar(c, 23, 187, 22, ui->edit_color, ui->edit_icon);
    c_narrow_clipped(c, 50, 188, ui->edit_tag[0] ? ui->edit_tag : "PLAYER", OP_SELTXT, true, 64);
    c_narrow(c, 50, 198, disc, OP_GOLD, false);

    /* 5 color swatches on right side of BADGE card */
    int sx = 122;
    int base_col = (ui->edit_color >= 5) ? (ui->edit_color - 4) : 0;
    for (int i = 0; i < 5; i++) {
        int cid = base_col + i;
        int sc = color_accent(cid), sbg = color_bg(cid);
        bool active = (cid == ui->edit_color);
        if (active) {
            c_fill(c, sx - 1, 187, 15, 13,
                   ui->tag_focus == ONLINE_TAG_FOCUS_COLOR ? OP_GOLD_HI : OP_WHITE);
        }
        c_fill(c, sx, 188, 13, 11, sc);
        c_fill(c, sx + 2, 190, 9, 7, sbg);
        c_fill(c, sx + 4, 192, 5, 3, sc);
        sx += 19;
    }

    c_narrow(c, 122, 208, "ICON", ui->tag_focus == ONLINE_TAG_FOCUS_ICON ? OP_GOLD_HI : OP_MUTED, false);
    c_draw_tri_left(c, 162, 209, OP_GOLD);
    c_narrow_center(c, 166, 44, 208, online_icon_label(ui->edit_icon),
                    ui->tag_focus == ONLINE_TAG_FOCUS_ICON ? OP_SELTXT : OP_GOLD_HI, true);
    c_draw_tri_right(c, 211, 209, OP_GOLD);

    /* Stacked REGION Card (x=16..224, y=230..263) */
    bool reg_foc = (ui->tag_focus == ONLINE_TAG_FOCUS_REGION);
    c_card_frame(c, 16, 230, 208, 33, "REGION", reg_foc ? OP_GOLD : OP_LINE, OP_GOLD);
    c_bevel_box(c, 23, 240, 100, 16, OP_SEL_HI, OP_SEL_LO,
                reg_foc ? OP_GOLD_HI : OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
    c_draw_tri_left(c, 27, 246, OP_GOLD_HI);
    c_narrow_center(c, 32, 82, 245, online_region_label(ui->edit_region), OP_SELTXT, true);
    c_draw_tri_right(c, 115, 246, OP_GOLD_HI);

    int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 18;
    if (ms > 999) ms = 999;
    char ms_s[16];
    snprintf(ms_s, sizeof ms_s, "%dMS", ms);
    c_draw_signal_bars(c, 134, 244, ping_bars(ms), ping_color(ms));
    c_narrow(c, 145, 244, ms_s, OP_GREEN_HI, false);
    c_narrow_right(c, 216, 244, "BEST", OP_GOLD, false);

    /* Device Key Note Strip (x=16..224, y=268..284) */
    c_bevel_box(c, 16, 268, 208, 16, OP_BAND, OP_MODAL,
                OP_SUBLINE, OP_LINE, OP_SHADOW, false, 1);
    c_draw_lock(c, 22, 272, OP_GOLD, OP_BAND);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_clipped(c, 33, 273, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 130);
    } else {
        c_narrow(c, 33, 273, "SD KEY \xc2\xb7 NO PASSWORD", OP_TEXT, true);
    }
    c_micro_badge(c, 168, 270, 50, 11, "ED25519", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);

    const char *keys[4] = { "A", "-", "+", "B" };
    const char *lbls[4] = { "PICK", "DEL", "SAVE", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GREEN, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_SELTXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

static void draw_tag_setup_screen(const online_ui_t *ui, online_canvas_t *c)
{
    if (c->rot90) {
        draw_tag_setup_tate(ui, c);
        return;
    }
    c_header_band(c);
    c_draw_crt_logo_mini(c, 16, 18);
    c_text8(c, 38, 19, "PLAYER TAG SETUP", OP_GOLD, true, -1);
    c_pill(c, 248, 17, 56, 11, OP_SEL, OP_GOLD, OP_SEL_LO);
    c_narrow_center(c, 248, 56, 19, "PROFILE", OP_SELTXT, true);

    /* Left Column: Name Input Box (x=16..196, y=35..65) */
    c_bevel_box(c, 16, 35, 180, 30, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, false, 1);
    c_narrow(c, 22, 38, "ARCADE TAG", OP_GOLD, false);
    char cnt[24];
    int tlen = (int)strlen(ui->edit_tag);
    if (tlen > ONLINE_TAG_MAX) tlen = ONLINE_TAG_MAX;
    snprintf(cnt, sizeof cnt, "%d/%d CHARS", tlen, ONLINE_TAG_MAX);
    c_narrow_right(c, 190, 38, cnt, OP_MUTED, false);

    c_recessed_well(c, 21, 47, 170, 14);
    int lx = 27;
    for (int i = 0; i < tlen && i < ONLINE_TAG_MAX; i++) {
        char chs[2] = { ui->edit_tag[i], 0 };
        c_text8(c, lx, 50, chs, OP_SELTXT, true, 1);
        lx += 9;
    }
    if (tlen < ONLINE_TAG_MAX && ((ui->frame / 20u) & 1u) == 0u) {
        c_fill_rgb(c, lx, 50, 7, 6, 0x36, 0x2a, 0x1a);
        c_fill(c, lx, 57, 7, 2, OP_GOLD_HI);
    }
    char disc[10];
    snprintf(disc, sizeof disc, "#%s", ui->profile.discriminator[0] ? ui->profile.discriminator : "0000");
    c_text8_right(c, 186, 50, disc, OP_MUTED, false);

    /* 8x5 Arcade Character Grid (x=16..196, y=69..184) */
    c_bevel_box(c, 16, 69, 180, 115, OP_CARD, OP_MODAL,
                ui->tag_focus == ONLINE_TAG_FOCUS_GRID ? OP_LINE : OP_SUBLINE,
                OP_LINE_HI, OP_LINE_LO, false, 1);

    const int kw = 20, kh = 19, gx0 = 22, gy0 = 74, step_x = 21, step_y = 21;
    for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 8; col++) {
            int bx = gx0 + col * step_x;
            int by = gy0 + r * step_y;
            const char *key = TAG_GRID[r][col];
            bool is_sel = (ui->tag_focus == ONLINE_TAG_FOCUS_GRID && r == ui->grid_r && col == ui->grid_c);
            bool is_del = !strcmp(key, "DEL");
            bool is_ok  = !strcmp(key, "OK");

            if (is_sel) {
                c_fill(c, bx, by, kw, kh, OP_GOLD_HI);
                if (is_ok)
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_GREEN, OP_GREEN_BG);
                else if (is_del)
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_SELRED_HI, OP_SELRED);
                else
                    c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4, OP_SEL_HI, OP_SEL_LO);
                if (strlen(key) == 1)
                    c_text8(c, bx + (kw - 8) / 2, by + 5, key, OP_SELTXT, true, 1);
                else
                    c_narrow_center(c, bx, kw, by + 6, key, OP_SELTXT, true);
            } else if (is_del) {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_SELRED_HI, OP_SELRED);
                c_hline(c, bx, by, kw, OP_RED);
                c_narrow_center(c, bx, kw, by + 5, key, OP_SELTXT, false);
            } else if (is_ok) {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_GREEN, OP_GREEN_BG);
                c_hline(c, bx, by, kw, OP_GREEN_HI);
                c_narrow_center(c, bx, kw, by + 5, key, OP_SELTXT, true);
            } else {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2, OP_BAND_HI, OP_BAND_LO);
                c_hline(c, bx, by, kw, OP_SUBLINE);
                c_vline(c, bx, by, kh - 2, OP_SUBLINE);
                c_text8(c, bx + (kw - 8) / 2, by + 5, key, OP_TEXT, true, 1);
            }
        }
    }

    /* Right Column: BADGE Card (x=202..304, y=38..116) */
    bool badge_foc = (ui->tag_focus == ONLINE_TAG_FOCUS_COLOR || ui->tag_focus == ONLINE_TAG_FOCUS_ICON);
    c_card_frame(c, 202, 38, 102, 78, "BADGE", badge_foc ? OP_GOLD : OP_LINE, OP_GOLD);
    c_draw_avatar(c, 211, 47, 22, ui->edit_color, ui->edit_icon);
    c_narrow_clipped(c, 237, 50, ui->edit_tag[0] ? ui->edit_tag : "PLAYER", OP_SELTXT, true, 62);
    c_narrow(c, 237, 60, disc, OP_GOLD, false);
    c_hline(c, 208, 74, 90, OP_SUBLINE);

    /* 5 primary swatches visible (cycles all 8 colors) */
    int sx = 210;
    int base_col = (ui->edit_color >= 5) ? (ui->edit_color - 4) : 0;
    for (int i = 0; i < 5; i++) {
        int cid = base_col + i;
        int sc = color_accent(cid), sbg = color_bg(cid);
        bool active = (cid == ui->edit_color);
        if (active) {
            c_fill(c, sx - 1, 79, 15, 13,
                   ui->tag_focus == ONLINE_TAG_FOCUS_COLOR ? OP_GOLD_HI : OP_WHITE);
        }
        c_fill(c, sx, 80, 13, 11, sc);
        c_fill(c, sx + 2, 82, 9, 7, sbg);
        c_fill(c, sx + 4, 84, 5, 3, sc);
        sx += 18;
    }

    c_narrow(c, 209, 100, "ICON", ui->tag_focus == ONLINE_TAG_FOCUS_ICON ? OP_GOLD_HI : OP_MUTED, false);
    c_draw_tri_left(c, 254, 101, OP_GOLD);
    c_narrow_center(c, 258, 30, 100, online_icon_label(ui->edit_icon),
                    ui->tag_focus == ONLINE_TAG_FOCUS_ICON ? OP_SELTXT : OP_GOLD_HI, true);
    c_draw_tri_right(c, 289, 101, OP_GOLD);

    /* Right Column: REGION Card (x=202..304, y=124..184) */
    bool reg_foc = (ui->tag_focus == ONLINE_TAG_FOCUS_REGION);
    c_card_frame(c, 202, 124, 102, 60, "REGION", reg_foc ? OP_GOLD : OP_LINE, OP_GOLD);
    c_bevel_box(c, 209, 135, 88, 16, OP_SEL_HI, OP_SEL_LO,
                reg_foc ? OP_GOLD_HI : OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
    c_draw_tri_left(c, 213, 141, OP_GOLD_HI);
    c_narrow_center(c, 218, 70, 140, online_region_label(ui->edit_region), OP_SELTXT, true);
    c_draw_tri_right(c, 290, 141, OP_GOLD_HI);

    int ms = ui->server_ping_ms > 0 ? ui->server_ping_ms : 18;
    if (ms > 999) ms = 999;
    char ms_s[16];
    snprintf(ms_s, sizeof ms_s, "%dMS", ms);
    c_draw_signal_bars(c, 212, 157, ping_bars(ms), ping_color(ms));
    c_narrow(c, 223, 157, ms_s, OP_GREEN_HI, false);
    c_narrow_right(c, 296, 157, "BEST", OP_GOLD, false);
    c_narrow_center(c, 202, 102, 170, "RELAY AUTO-PICK", OP_MUTED, false);

    /* Local Device Key Note Strip (x=16..304, y=189..204) */
    c_bevel_box(c, 16, 189, 288, 15, OP_BAND, OP_MODAL,
                OP_SUBLINE, OP_LINE, OP_SHADOW, false, 1);
    c_draw_lock(c, 22, 192, OP_GOLD, OP_BAND);
    if (ui->toast_timer > 0 && ui->toast[0]) {
        c_narrow_clipped(c, 33, 193, ui->toast, ui->toast_is_err ? OP_RED_HI : OP_GOLD_HI, true, 208);
    } else {
        c_narrow(c, 33, 193, "DEVICE KEY ON SD \xc2\xb7 NO PASSWORD", OP_TEXT, true);
    }
    c_micro_badge(c, 247, 191, 52, 11, "ED25519", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);

    const char *keys[4] = { "A", "-", "+", "B" };
    const char *lbls[4] = { "PICK", "DEL", "SAVE", "BACK" };
    const int pcols[4]  = { OP_GOLD, OP_GOLD, OP_GREEN, OP_DIM };
    const int lcols[4]  = { OP_TEXT, OP_TEXT, OP_SELTXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 4);
}

/* --------------------- Screen 4: Online Pause & Exit Confirm --------------- */

static void draw_sample_nes_backdrop(online_canvas_t *c)
{
    c->track_ui = false;
    c_vgrad_rgb(c, 0, 0, ONLINE_W, 110, 0x08, 0x0b, 0x16, 0x12, 0x18, 0x28);
    static const uint8_t ridge[21] = {86,82,78,76,80,85,74,68,70,76,84,88,80,72,66,70,78,84,82,76,80};
    for (int x = 0; x < ONLINE_W; x++) {
        int i = x / 16, rem = x % 16;
        int h = (ridge[i] * (16 - rem) + ridge[i < 20 ? i + 1 : 20] * rem) / 16;
        c_fill_rgb(c, x, h, 1, 120 - h, 0x10, 0x1a, 0x24);
        c_put_raw(c, x, h, pack_pixel(c->rgb_mode, 0x1c, 0x2b, 0x36));
    }
    for (int x = 0; x < ONLINE_W; x += 8) {
        int ch = 112 + ((x * 7) % 15);
        c_fill_rgb(c, x, ch, 8, 150 - ch, 0x0d, 0x1f, 0x14);
        c_fill_rgb(c, x + 1, ch, 6, 3, 0x16, 0x32, 0x1e);
    }
    c_vgrad_rgb(c, 0, 152, ONLINE_W, 88, 0x0b, 0x18, 0x2b, 0x06, 0x0d, 0x18);
    c_fill_rgb(c, 0, 136, ONLINE_W, 4, 0x2e, 0x26, 0x1f);
    c_fill_rgb(c, 0, 140, ONLINE_W, 12, 0x1d, 0x18, 0x14);
    for (int bx = 0; bx < ONLINE_W; bx += 16) {
        c_fill_rgb(c, bx, 140, 14, 2, 0x3a, 0x2e, 0x22);
        c_fill_rgb(c, bx + 2, 143, 10, 6, 0x26, 0x1f, 0x19);
        c_fill_rgb(c, bx, 152, 4, 24, 0x18, 0x15, 0x12);
    }
    c->track_ui = true;
}

static void draw_sample_tate_backdrop(online_canvas_t *c)
{
    c->track_ui = false;
    c_vgrad_rgb(c, 0, 0, ONLINE_TATE_W, ONLINE_TATE_H, 0x06, 0x0a, 0x16, 0x10, 0x1c, 0x2a);
    for (int y = 24; y < ONLINE_TATE_H; y += 28) {
        c_fill_rgb(c, 0, y, ONLINE_TATE_W, 1, 0x12, 0x26, 0x34);
    }
    for (int x = 20; x < ONLINE_TATE_W; x += 24) {
        c_fill_rgb(c, x, 0, 1, ONLINE_TATE_H, 0x0e, 0x1e, 0x2c);
    }
    c->track_ui = true;
}

static void draw_pause_screen_tate(const online_pause_state_t *ps, online_canvas_t *c,
                                   bool draw_sample_backdrop)
{
    if (draw_sample_backdrop) draw_sample_tate_backdrop(c);

    /* Main Pause Card (x=16..222 + 2px shadow = 224, y=18..188) */
    const int mx = 16, my = 18, mw = 206, mh = 170;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 24, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 26, mw - 4, OP_LINE);
    c_fill(c, mx + 8, my + 8, 4, 4, OP_GREEN);
    c_text8(c, mx + 15, my + 6, "TATE PAUSE", OP_GOLD, true, -1);
    char sub[64];
    snprintf(sub, sizeof sub, "%.20s \xc2\xb7 TATE 240P", ps->title[0] ? ps->title : "DODONPACHI");
    c_narrow_clipped(c, mx + 15, my + 16, sub, OP_CYAN, false, 146);
    c_micro_badge(c, mx + mw - 38, my + 6, 31, 10, "LIVE", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);

    /* Telemetry Well */
    const int tx = mx + 7, ty = my + 31, tw = mw - 14, th = 18;
    c_recessed_well(c, tx, ty, tw, th);
    int pms = ps->ping_ms > 0 ? ps->ping_ms : 24;
    if (pms > 999) pms = 999;
    c_draw_signal_bars(c, tx + 6, ty + 5, ping_bars(pms), ping_color(pms));
    char pstr[16], dstr[20];
    snprintf(pstr, sizeof pstr, "%dMS", pms);
    c_narrow(c, tx + 17, ty + 5, pstr, OP_GREEN_HI, true);
    c_narrow(c, tx + 44, ty + 5, "\xc2\xb7", OP_LINE, false);
    c_narrow(c, tx + 50, ty + 5, ps->net_label[0] ? ps->net_label : "LOCKSTEP 2F", OP_GOLD, true);
    snprintf(dstr, sizeof dstr, "%d DESYNC", ps->desync_count);
    c_narrow_right(c, tx + tw - 5, ty + 5, dstr, ps->desync_count == 0 ? OP_GREEN_HI : OP_RED_HI, true);

    char friend_row[32];
    snprintf(friend_row, sizeof friend_row, "%s: %.8s",
             ps->friend_added ? "FRIENDED" : "ADD FRIEND",
             ps->peer_tag[0] ? ps->peer_tag : "PEER");
    const char *labels[4] = {
        "RESUME MATCH",
        friend_row,
        ps->peer_blocked ? "PLAYER BLOCKED" : "BLOCK PLAYER",
        "EXIT TO LOBBY",
    };
    const int accents[4] = { OP_GOLD, OP_GREEN, OP_RED, OP_LINE };
    const int tcols[4]   = { OP_TEXT, OP_TEXT, OP_ORANGE, OP_TEXT };
    const char *syms[4]  = { ">", "+", "!", ">" };

    int iy = my + 54;
    const int row_h = 21;
    for (int i = 0; i < 4; i++) {
        int rx = mx + 7, rw = mw - 14;
        bool is_sel = (i == ps->sel);
        if (is_sel) {
            c_bevel_box(c, rx, iy, rw, row_h, OP_SEL_HI, OP_SEL_LO,
                        OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
            c_fill(c, rx + 1, iy + 1, 2, row_h - 2, OP_GOLD_HI);
            c_text8(c, rx + 7, iy + 6, labels[i], OP_SELTXT, true, 19);
            c_text8_right(c, rx + rw - 5, iy + 6, syms[i], OP_GOLD_HI, true);
        } else {
            c_bevel_box(c, rx, iy, rw, row_h, OP_BAND, OP_CARD_LO,
                        OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            c_fill(c, rx + 1, iy + 3, 2, row_h - 6, accents[i]);
            c_text8(c, rx + 7, iy + 6, labels[i], tcols[i], true, 19);
            c_narrow_right(c, rx + rw - 6, iy + 7, syms[i], accents[i], false);
        }
        iy += row_h + 4;
    }

    c_hline(c, mx + 8, my + mh - 16, mw - 16, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 11, "A: SELECT   B: RESUME", OP_GOLD, false);

    /* Bottom Row: MATCH STATUS (left) + EXIT CONFIRM (right) (y=194..283) */
    const int sy0 = 194, sh = 89;
    c_bevel_box(c, 16, sy0, 100, sh, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, true, 1);
    c_vgrad(c, 17, sy0 + 1, 98, 14, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, 17, sy0 + 15, 98, OP_SUBLINE);
    c_narrow_center(c, 16, 100, sy0 + 5, "MATCH STATUS", OP_GOLD, true);

    int lt = ps->loss_tenths < 0 ? 0 : (ps->loss_tenths > 999 ? 999 : ps->loss_tenths);
    char loss_s[16];
    snprintf(loss_s, sizeof loss_s, "%d.%d%%", lt / 10, lt % 10);
    const char *sk[4] = { "PEER", "MODE", "LOSS", "FPS" };
    const char *sv[4] = {
        ps->peer_tag[0] ? ps->peer_tag : "SHMUP97",
        ps->mode_label[0] ? ps->mode_label : "2P TATE",
        loss_s,
        "60.0"
    };
    const int svc[4] = { OP_TEXT, OP_GOLD, OP_GREEN_HI, OP_GREEN_HI };
    int ry = sy0 + 22;
    for (int i = 0; i < 4; i++) {
        c_narrow(c, 21, ry, sk[i], OP_MUTED, false);
        c_narrow_right(c, 111, ry, sv[i], svc[i], false);
        ry += 15;
    }

    const int ex = 122, ew = 100;
    c_bevel_box(c, ex, sy0, ew, sh, OP_CARD_HI, OP_MODAL,
                OP_RED, OP_RED_HI, OP_SELRED, true, 2);
    c_vgrad(c, ex + 2, sy0 + 2, ew - 4, 15, OP_SELRED_HI, OP_SELRED);
    c_hline(c, ex + 2, sy0 + 17, ew - 4, OP_RED);
    c_narrow_center(c, ex, ew, sy0 + 6, "EXIT CONFIRM", OP_SELTXT, true);
    c_narrow_center(c, ex, ew, sy0 + 24, "END TATE MATCH", OP_GOLD_HI, true);
    c_narrow_center(c, ex, ew, sy0 + 36, "BACK TO LOBBY", OP_DIM, false);

    c_bevel_box(c, ex + 7, sy0 + 50, ew - 14, 14, OP_SELRED_HI, OP_SELRED,
                OP_RED, OP_RED_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, ex + 7, ew - 14, sy0 + 54, "A  EXIT MATCH", OP_SELTXT, true);
    c_bevel_box(c, ex + 7, sy0 + 68, ew - 14, 14, OP_SEL_HI, OP_SEL_LO,
                OP_GOLD, OP_GOLD_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, ex + 7, ew - 14, sy0 + 72, "B  STAY", OP_SELTXT, true);

    const char *keys[3] = { "A", "B", "+" };
    const char *lbls[3] = { "OK", "RESUME", "MENU" };
    const int pcols[3]  = { OP_GOLD, OP_DIM, OP_GOLD };
    const int lcols[3]  = { OP_TEXT, OP_TEXT, OP_TEXT };
    draw_footer_keys(c, keys, lbls, pcols, lcols, 3);
}

void online_draw_pause_screen(const online_pause_state_t *ps, online_canvas_t *c,
                              bool draw_sample_backdrop)
{
    if (c->rot90) {
        draw_pause_screen_tate(ps, c, draw_sample_backdrop);
        return;
    }
    if (draw_sample_backdrop) draw_sample_nes_backdrop(c);

    /* Main Beveled Pause Modal Card (x=16..204, y=18..203) */
    const int mx = 16, my = 18, mw = 188, mh = 185;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, true, 2);

    c_vgrad(c, mx + 2, my + 2, mw - 4, 24, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 26, mw - 4, OP_LINE);
    c_fill(c, mx + 8, my + 8, 4, 4, OP_GREEN);
    c_text8(c, mx + 15, my + 6, "ONLINE PAUSE", OP_GOLD, true, -1);
    char sub[64];
    snprintf(sub, sizeof sub, "%.32s \xc2\xb7 NES \xc2\xb7 FCEUGX",
             ps->title[0] ? ps->title : "CONTRA");
    c_narrow_clipped(c, mx + 15, my + 16, sub, OP_DIM, false, 130);
    c_micro_badge(c, mx + mw - 38, my + 6, 31, 10, "LIVE", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);

    /* Live Telemetry Bar */
    const int tx = mx + 7, ty = my + 32, tw = mw - 14, th = 20;
    c_recessed_well(c, tx, ty, tw, th);
    int pms = ps->ping_ms > 0 ? ps->ping_ms : 24;
    if (pms > 999) pms = 999;
    c_draw_signal_bars(c, tx + 7, ty + 6, ping_bars(pms), ping_color(pms));
    char pstr[16], dstr[20];
    snprintf(pstr, sizeof pstr, "%dMS", pms);
    c_narrow(c, tx + 18, ty + 6, pstr, OP_GREEN_HI, true);
    c_narrow(c, tx + 45, ty + 6, "\xc2\xb7", OP_LINE, false);
    c_narrow(c, tx + 51, ty + 6, ps->net_label[0] ? ps->net_label : "ROLLBACK 2F", OP_GOLD, true);
    c_narrow(c, tx + 117, ty + 6, "\xc2\xb7", OP_LINE, false);
    snprintf(dstr, sizeof dstr, "%d DESYNC", ps->desync_count);
    c_narrow(c, tx + 123, ty + 6, dstr, ps->desync_count == 0 ? OP_GREEN_HI : OP_RED_HI, true);

    /* 4 Pause Menu Rows */
    char friend_row[32];
    snprintf(friend_row, sizeof friend_row, "%s: %.8s",
             ps->friend_added ? "FRIENDED" : "ADD FRIEND",
             ps->peer_tag[0] ? ps->peer_tag : "PEER");
    const char *labels[4] = {
        "RESUME MATCH",
        friend_row,
        ps->peer_blocked ? "PLAYER BLOCKED" : "BLOCK PLAYER",
        "EXIT TO LOBBY",
    };
    const int accents[4] = { OP_GOLD, OP_GREEN, OP_RED, OP_LINE };
    const int tcols[4]   = { OP_TEXT, OP_TEXT, OP_ORANGE, OP_TEXT };
    const char *syms[4]  = { ">", "+", "!", ">" };

    int iy = my + 59;
    const int row_h = 22;
    for (int i = 0; i < 4; i++) {
        int rx = mx + 7, rw = mw - 14;
        bool is_sel = (i == ps->sel);
        if (is_sel) {
            c_bevel_box(c, rx, iy, rw, row_h, OP_SEL_HI, OP_SEL_LO,
                        OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
            c_fill(c, rx + 1, iy + 1, 2, row_h - 2, OP_GOLD_HI);
            c_text8(c, rx + 7, iy + 7, labels[i], OP_SELTXT, true, 19);
            c_text8_right(c, rx + rw - 5, iy + 7, syms[i], OP_GOLD_HI, true);
        } else {
            c_bevel_box(c, rx, iy, rw, row_h, OP_BAND, OP_CARD_LO,
                        OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            c_fill(c, rx + 1, iy + 3, 2, row_h - 6, accents[i]);
            c_text8(c, rx + 7, iy + 7, labels[i], tcols[i], true, 19);
            c_narrow_right(c, rx + rw - 6, iy + 8, syms[i], accents[i], false);
        }
        iy += row_h + 4;
    }

    c_hline(c, mx + 8, my + mh - 20, mw - 16, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 13, "A: SELECT   B: RESUME MATCH", OP_GOLD, false);

    /* Right Top Card: MATCH STATUS (x=209..302, y=18..86) */
    const int px = 209, pw = 93;
    c_bevel_box(c, px, 18, pw, 68, OP_CARD_HI, OP_CARD_LO,
                OP_LINE, OP_LINE_HI, OP_LINE_LO, true, 1);
    c_vgrad(c, px + 1, 19, pw - 2, 14, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, px + 1, 33, pw - 2, OP_SUBLINE);
    c_narrow_center(c, px, pw, 23, "MATCH STATUS", OP_GOLD, true);

    int lt = ps->loss_tenths < 0 ? 0 : (ps->loss_tenths > 999 ? 999 : ps->loss_tenths);
    char loss_s[16];
    snprintf(loss_s, sizeof loss_s, "%d.%d%%", lt / 10, lt % 10);
    const char *sk[4] = { "PEER", "MODE", "LOSS", "FPS" };
    const char *sv[4] = {
        ps->peer_tag[0] ? ps->peer_tag : "CRT_KID",
        ps->mode_label[0] ? ps->mode_label : "2P CO-OP",
        loss_s,
        "60.0 NTSC"
    };
    const int svc[4] = { OP_TEXT, OP_GOLD, OP_GREEN_HI, OP_GREEN_HI };
    int sy = 38;
    for (int i = 0; i < 4; i++) {
        c_narrow(c, px + 5, sy, sk[i], OP_MUTED, false);
        c_narrow_right(c, px + pw - 5, sy, sv[i], svc[i], false);
        sy += 11;
    }

    /* Right Bottom Card: Standing EXIT CONFIRM Modal (x=209..302, y=93..203) */
    const int ex = 209, ey = 93, ew = 93, eh = 110;
    c_bevel_box(c, ex, ey, ew, eh, OP_CARD_HI, OP_MODAL,
                OP_RED, OP_RED_HI, OP_SELRED, true, 2);
    c_vgrad(c, ex + 2, ey + 2, ew - 4, 16, OP_SELRED_HI, OP_SELRED);
    c_hline(c, ex + 2, ey + 18, ew - 4, OP_RED);
    c_narrow_center(c, ex, ew, ey + 7, "EXIT CONFIRM", OP_SELTXT, true);

    c_narrow_center(c, ex, ew, ey + 25, "ARE YOU SURE?", OP_GOLD_HI, true);
    c_hline(c, ex + 8, ey + 36, ew - 16, OP_SUBLINE);
    c_narrow_center(c, ex, ew, ey + 42, "ENDS ONLINE", OP_TEXT, false);
    c_narrow_center(c, ex, ew, ey + 52, "MATCH & BACK", OP_DIM, false);
    c_narrow_center(c, ex, ew, ey + 62, "TO LOBBY", OP_DIM, false);

    c_bevel_box(c, ex + 7, ey + 74, ew - 14, 13, OP_SELRED_HI, OP_SELRED,
                OP_RED, OP_RED_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, ex + 7, ew - 14, ey + 77, "A  EXIT MATCH", OP_SELTXT, true);

    c_bevel_box(c, ex + 7, ey + 90, ew - 14, 13, OP_SEL_HI, OP_SEL_LO,
                OP_GOLD, OP_GOLD_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, ex + 7, ew - 14, ey + 93, "B  STAY", OP_SELTXT, true);

    /* Footer bar */
    c_footer_band(c);
    int fy = 213;
    c_narrow(c, 16, fy + 1, "NTSC 240P \xc2\xb7 60HZ", OP_TEXT, true);
    c_vline(c, 111, fy, 9, OP_LINE);
    c_narrow(c, 116, fy + 1, "FCEUGX", OP_GOLD, true);
    c_vline(c, 157, fy, 9, OP_LINE);
    c_key_hint(c, 163, fy, "A", "OK", OP_GOLD, OP_TEXT, true);
    c_key_hint(c, 201, fy, "B", "RESUME", OP_DIM, OP_TEXT, true);
    c_key_hint(c, 262, fy, "+", "MENU", OP_GOLD, OP_TEXT, true);
}

/* --------------------- Popups (Code Entry, Host, Add Friend) --------------- */

static const char *const CODE_GRID[5][8] = {
    { "2", "3", "4", "5", "6", "7", "8", "9" },
    { "A", "B", "C", "D", "E", "F", "G", "H" },
    { "J", "K", "L", "M", "N", "P", "Q", "R" },
    { "S", "T", "U", "V", "W", "X", "Y", "Z" },
    { "CLR", "", "", "", "", "", "DEL", "GO" },
};

static void draw_code_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    const bool tate = c->rot90;
    const int mx = tate ? 18 : 40;
    const int my = tate ? 52 : 24;
    const int mw = tate ? 204 : 240;
    const int mh = tate ? 216 : 192;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);
    c_text8(c, mx + 8, my + 8, tate ? "TATE ROOM CODE" : "ENTER ROOM CODE", OP_GOLD, true, -1);
    c_micro_badge(c, mx + mw - 52, my + 6, 44, 11, "4 CHARS", OP_SEL, OP_GOLD, OP_SELTXT);

    /* 4 LED Code Slots */
    int slen = (int)strlen(ui->code_buf);
    int sx0 = tate ? (mx + 22) : (mx + 44);
    int sy  = tate ? (my + 32) : (my + 28);
    int sstep = tate ? 42 : 40;
    int sw = tate ? 34 : 32;
    int sh = tate ? 26 : 24;
    for (int i = 0; i < 4; i++) {
        int sx = sx0 + i * sstep;
        bool active = (i == slen);
        c_bevel_box(c, sx, sy, sw, sh, OP_MODAL, OP_MODAL,
                    active ? OP_GOLD_HI : (i < slen ? OP_GREEN : OP_SUBLINE),
                    active ? OP_GOLD_HI : OP_LINE, OP_SHADOW, false, 1);
        if (i < slen) {
            char chs[2] = { ui->code_buf[i], 0 };
            c_text8(c, sx + (sw - 8) / 2, sy + (sh - 8) / 2, chs, OP_SELTXT, true, 1);
        } else if (active && ((ui->frame / 20u) & 1u) == 0u) {
            c_fill(c, sx + (sw - 12) / 2, sy + sh - 7, 12, 2, OP_GOLD_HI);
        }
    }

    /* 8x5 Crockford Base32 Keypad */
    const int kw  = tate ? 22 : 24;
    const int kh  = tate ? 20 : 18;
    const int gx0 = tate ? (mx + 7) : (mx + 16);
    const int gy0 = tate ? (my + 70) : (my + 60);
    const int stx = tate ? 24 : 26;
    const int sty = tate ? 22 : 21;
    for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 8; col++) {
            const char *k = CODE_GRID[r][col];
            if (!k[0]) continue;
            int bx = gx0 + col * stx, by = gy0 + r * sty;
            bool sel = (r == ui->code_r && col == ui->code_c);
            bool is_go = !strcmp(k, "GO");
            bool is_del = !strcmp(k, "DEL") || !strcmp(k, "CLR");
            if (sel) {
                c_fill(c, bx, by, kw, kh, OP_GOLD_HI);
                c_vgrad(c, bx + 2, by + 2, kw - 4, kh - 4,
                        is_go ? OP_GREEN : (is_del ? OP_SELRED_HI : OP_SEL_HI),
                        is_go ? OP_GREEN_BG : (is_del ? OP_SELRED : OP_SEL_LO));
            } else {
                c_fill(c, bx, by, kw, kh, OP_SHADOW);
                c_vgrad(c, bx, by, kw, kh - 2,
                        is_go ? OP_GREEN : (is_del ? OP_SELRED_HI : OP_BAND_HI),
                        is_go ? OP_GREEN_BG : (is_del ? OP_SELRED : OP_BAND_LO));
            }
            if (strlen(k) == 1)
                c_text8(c, bx + (kw - 8) / 2, by + (kh - 8) / 2, k, sel ? OP_SELTXT : OP_TEXT, true, 1);
            else
                c_narrow_center(c, bx, kw, by + (kh - 7) / 2, k, OP_SELTXT, sel);
        }
    }

    c_hline(c, mx + 10, my + mh - 20, mw - 20, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 13,
                    tate ? "A:PICK -:DEL +:JOIN B:BACK" : "A: PICK  -: DEL  +: JOIN  B: CANCEL",
                    OP_GOLD, false);
}

static void draw_host_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    const bool tate = c->rot90;
    const bool locked = ui->host_rom_locked;

    const online_rom_entry_t *rom = host_selected_rom(ui);
    enum core rcore = rom ? rom->core : (ui->tate_ui ? ARCADE_TATE : NES);
    bool rom_is_snes = (rcore == SNES);
    bool rom_is_gen  = (rcore == GENESIS);
    bool rom_is_arc  = (rcore == ARCADE);
    bool rom_is_tate = (rcore == ARCADE_TATE || (!locked && ui->tate_ui));
    bool rom_has_patches = (!rom_is_arc && !rom_is_tate);
    const online_patch_index_t *pidx = patches_for_core(ui, rcore);
    const online_patch_entry_t *pat = (rom_has_patches && ui->host_patch_idx >= 0 && ui->host_patch_idx < pidx->count)
                                      ? &pidx->items[ui->host_patch_idx] : NULL;

    int vis_rows[6];
    int n_vis = online_ui_host_visible_rows(ui, vis_rows);
    int n_opt = n_vis > 0 ? n_vis - 1 : 0; /* all rows except CREATE (row 5) */

    /* Tightened CRT-safe modal bounds (strictly inside 16px safe area with comfortable bezel margin,
     * accounting for the 2px drop shadow of c_bevel_box):
     *   Horizontal safe: x:16..304, y:16..224 -> mx=28, mw=264 (shadow x:30..294)
     *   TATE safe:       x:16..224, y:16..304 -> mx=22, mw=194 (shadow x:24..218) */
    const int mx = tate ? 22 : 28;
    const int mw = tate ? 194 : 264;
    int mh, my;
    if (tate) {
        if (locked) {
            mh = (n_opt <= 3) ? 212 : 244;
            my = (ONLINE_TATE_H - mh) / 2;
        } else {
            mh = 242;
            my = 36;
        }
    } else {
        if (locked) {
            mh = (n_opt <= 3) ? 162 : 180;
            my = (ONLINE_H - mh) / 2;
        } else {
            mh = 178;
            my = 30;
        }
    }

    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);

    const char *host_hdr = rom_is_tate ? (tate ? "HOST TATE ROOM" : "HOST TATE MATCH")
                         : (rom_is_arc ? "HOST ARCADE MATCH"
                         : (rom_is_gen ? "HOST GENESIS MATCH"
                         : (rom_is_snes ? "HOST SNES MATCH" : "HOST NES MATCH")));
    c_text8(c, mx + 8, my + 8, host_hdr, OP_GOLD, true, tate ? 14 : 18);

    const char *eng_lbl = (rom && rom->engine[0]) ? online_engine_short_label(rom->engine)
                        : (rom_is_gen ? "GENPLUS-GX"
                          : (rom_is_snes ? "SNES9XGX"
                            : ((rom_is_arc || rom_is_tate) ? "FBA2012" : "FCEUGX")));
    int eng_w = c_narrow_width(eng_lbl) + 10;
    if (eng_w < 38) eng_w = 38;
    if (pat && !tate) {
        c_micro_badge(c, mx + mw - eng_w - 36, my + 6, 26, 11, "MOD", OP_BLUE_BG, OP_PURPLE, OP_WHITE);
    }
    int eng_bg = rom_is_tate ? OP_CYAN_BG : (rom_is_arc ? OP_AMBER_BG : ((rom_is_gen || rom_is_snes) ? OP_BLUE_BG : OP_AMBER_BG));
    int eng_bd = rom_is_tate ? OP_CYAN : (rom_is_arc ? OP_ORANGE : (rom_is_gen ? OP_BLUE : (rom_is_snes ? OP_PURPLE : OP_GOLD)));
    int eng_tc = (rom_is_tate || rom_is_arc || rom_is_gen || rom_is_snes) ? OP_WHITE : OP_GOLD_HI;
    c_micro_badge(c, mx + mw - eng_w - 8, my + 6, eng_w, 11, eng_lbl, eng_bg, eng_bd, eng_tc);

    const char *row_labels[5] = {
        rom_is_tate ? "TATE ROM"
                    : (rom_is_arc ? "ARC ROM"
                    : (rom_is_gen ? "GEN ROM" : (rom_is_snes ? "SNES ROM" : "NES ROM"))),
        "PATCH", "VISIBILITY", "NETPLAY", "INPUT DELAY"
    };
    char vals[5][64];
    snprintf(vals[0], sizeof vals[0], "%.47s",
             rom ? rom->title : (rom_is_tate ? "NO TATE ZIPS ON SD" : "NO ONLINE ROMS ON SD"));
    if (!rom_has_patches) {
        snprintf(vals[1], sizeof vals[1], tate ? "ZIP SHA-256 MATCH" : "NONE (ZIP SHA-256 MATCH)");
    } else if (pat) {
        char kbs[20];
        format_patch_kb(pat->size, kbs, sizeof kbs);
        snprintf(vals[1], sizeof vals[1], "%.24s (%s)", pat->filename, kbs);
    } else {
        snprintf(vals[1], sizeof vals[1], "NONE (CLASSIC) \xc2\xb7 %d ON SD", pidx->count);
    }
    snprintf(vals[2], sizeof vals[2], "%s", ui->host_private ? "PRIVATE (CODE)" : "PUBLIC LOBBY");
    snprintf(vals[3], sizeof vals[3], "%s", ui->host_rollback ? "ROLLBACK" : "LOCKSTEP");
    snprintf(vals[4], sizeof vals[4], "%d FRAMES", ui->host_delay);

    char sha_line[80];
    if (rom && pat) {
        char kbs[20];
        format_patch_kb(pat->size, kbs, sizeof kbs);
        if (locked)
            snprintf(sha_line, sizeof sha_line, "MOD: %.22s (%s) \xc2\xb7 %s",
                     pat->filename, kbs, pat->format == ONLINE_PATCH_FMT_BPS ? "BPS" : "IPS");
        else
            snprintf(sha_line, sizeof sha_line, "SOFT-PATCH IN RAM (%s) \xc2\xb7 STOCK ROM SAFE",
                     pat->format == ONLINE_PATCH_FMT_BPS ? "BPS+CRC32" : "IPS");
    } else if (rom && (rom_is_arc || rom_is_tate)) {
        if (rom->sha256[0])
            snprintf(sha_line, sizeof sha_line, tate ? "SHA: %.10s... \xc2\xb7 %s"
                                                     : "ZIP SHA: %.12s... \xc2\xb7 %s",
                     rom->sha256, eng_lbl);
        else
            snprintf(sha_line, sizeof sha_line, "ZIP READY \xc2\xb7 SHA-256 ON CREATE");
    } else if (rom) {
        if (rom->sha256[0])
            snprintf(sha_line, sizeof sha_line, locked ? "SHA: %.16s... \xc2\xb7 LOCKED TO GAME"
                                                       : "BASE SHA: %.14s... \xc2\xb7 %s",
                     rom->sha256, eng_lbl);
        else
            snprintf(sha_line, sizeof sha_line, "READY \xc2\xb7 SHA-256 COMPUTED ON CREATE");
    } else {
        snprintf(sha_line, sizeof sha_line,
                 rom_is_tate ? "ADD ZIPS TO SD:/ROMS/ARCADE/TATE"
                             : "ADD ROMS TO NES/SNES/GENESIS/ARCADE ON SD");
    }

    int ry = my + 26;
    if (locked) {
        /* Prominent locked game banner (NO ROM-picker row!) */
        int card_h = tate ? 32 : 26;
        c_bevel_box(c, mx + 8, ry, mw - 16, card_h, OP_BAND_HI, OP_MODAL,
                    eng_bd, OP_GOLD_HI, OP_SHADOW, false, 1);
        c_fill(c, mx + 9, ry + 1, 2, card_h - 2, OP_GOLD_HI);

        const char *gtitle = rom ? rom->title : "MISSING ROM";
        int max_ch = tate ? 20 : 28;
        int tlen = (int)strlen(gtitle);
        if (tlen > max_ch) tlen = max_ch;
        int tx = mx + 8 + ((mw - 16) - tlen * 8) / 2;
        if (tx < mx + 14) tx = mx + 14;
        c_text8(c, tx, ry + (tate ? 5 : 4), gtitle, OP_SELTXT, true, max_ch);
        draw_centered_or_clipped(c, mx + 14, mw - 28, ry + (tate ? 19 : 16), sha_line,
                                 rom ? (pat ? OP_CYAN : OP_GREEN_HI) : OP_RED_HI, false);
        ry += card_h + (tate ? 7 : 4);
    }

    /* Draw interactive option rows (excludes row 0 when host_rom_locked) */
    for (int k = 0; k < n_opt; k++) {
        int i = vis_rows[k];
        bool sel = (ui->host_row == i);
        if (tate) {
            int rh = locked ? 28 : 26;
            int step = locked ? 32 : 29;
            if (sel) {
                c_bevel_box(c, mx + 8, ry, mw - 16, rh, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, mx + 9, ry + 1, 2, rh - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, mx + 8, ry, mw - 16, rh, OP_BAND, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }
            c_narrow(c, mx + 14, ry + 4, row_labels[i], sel ? OP_GOLD_HI : OP_MUTED, sel);
            if (sel) {
                c_draw_tri_left(c, mx + 14, ry + (locked ? 16 : 15), OP_GOLD_HI);
                c_draw_tri_right(c, mx + mw - 18, ry + (locked ? 16 : 15), OP_GOLD_HI);
            }
            int val_c = sel ? OP_SELTXT : ((i == 1 && pat) ? OP_CYAN : OP_TEXT);
            c_narrow_clipped(c, mx + (sel ? 22 : 14), ry + (locked ? 15 : 14), vals[i], val_c, sel, mw - 44);
            ry += step;
        } else {
            const int rh = 17, step = 19;
            if (sel) {
                c_bevel_box(c, mx + 8, ry, mw - 16, rh, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, mx + 9, ry + 1, 2, rh - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, mx + 8, ry, mw - 16, rh, OP_BAND, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }
            c_narrow(c, mx + 15, ry + 5, row_labels[i], sel ? OP_GOLD_HI : OP_DIM, sel);
            if (sel) {
                c_draw_tri_left(c, mx + 88, ry + 5, OP_GOLD_HI);
                c_draw_tri_right(c, mx + mw - 18, ry + 5, OP_GOLD_HI);
            }
            int val_c = sel ? OP_SELTXT : ((i == 1 && pat) ? OP_CYAN : OP_TEXT);
            c_narrow_clipped(c, mx + 96, ry + 5, vals[i], val_c, sel, mw - 120);
            ry += step;
        }
    }

    if (!locked) {
        draw_centered_or_clipped(c, mx + 8, mw - 16, ry + 2, sha_line,
                                 rom ? (pat ? OP_CYAN : OP_GREEN_HI) : OP_RED_HI, false);
        ry += 13;
    } else {
        ry += (tate ? 6 : 4);
    }

    /* Create button (row 5) */
    bool c_sel = (ui->host_row == 5);
    int btn_x = tate ? (mx + 12) : (mx + 26);
    int btn_w = tate ? (mw - 24) : (mw - 52);
    int btn_h = tate ? 22 : 20;
    int max_btn_y = my + mh - 23 - btn_h;
    int btn_y = ry <= max_btn_y ? ry : max_btn_y;
    c_bevel_box(c, btn_x, btn_y, btn_w, btn_h,
                c_sel ? OP_GREEN : OP_GREEN_BG, OP_GREEN_LO,
                c_sel ? OP_GOLD_HI : OP_GREEN,
                c_sel ? OP_GOLD_HI : OP_GREEN_HI, OP_SHADOW, false, 1);
    draw_centered_or_clipped(c, btn_x + 4, btn_w - 8, btn_y + (btn_h - 7) / 2,
                             pat ? "CREATE [MOD] ROOM & STAGE PATCH"
                                 : (rom_is_tate ? "CREATE TATE ROOM & OPEN" : "CREATE ROOM & OPEN LOBBY"),
                             OP_SELTXT, true);

    c_hline(c, mx + 10, my + mh - 19, mw - 20, OP_SUBLINE);
    draw_centered_or_clipped(c, mx + 8, mw - 16, my + mh - 13,
                             tate ? "L/R:SET  A:CREATE  B:BACK"
                                  : "L/R: CHANGE   A: CREATE/SET   B: BACK",
                             OP_GOLD, false);
}

static void draw_patch_picker_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    enum core hcore = host_selected_core(ui);
    bool is_snes = (hcore == SNES);
    bool is_gen  = (hcore == GENESIS);
    const online_patch_index_t *pidx = patches_for_core(ui, hcore);
    const char *pdir_lbl = is_gen ? "SD:/PATCHES/GENESIS/"
                                  : (is_snes ? "SD:/PATCHES/SNES/" : "SD:/PATCHES/NES/");

    const int mx = 20, my = 20, mw = 280, mh = 198;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);
    c_text8(c, mx + 10, my + 8, "USER PATCH PICKER", OP_GOLD, true, -1);

    char cnt_b[24];
    snprintf(cnt_b, sizeof cnt_b, "%d FOUND", pidx->count);
    c_micro_badge(c, mx + mw - 58, my + 6, 50, 11, cnt_b, OP_BLUE_BG, OP_PURPLE, OP_WHITE);

    char sub_hdr[64];
    snprintf(sub_hdr, sizeof sub_hdr, "%s \xc2\xb7 MAX 256 KB \xc2\xb7 ROMS UNALTERED", pdir_lbl);
    c_narrow(c, mx + 10, my + 26, sub_hdr, OP_DIM, false);
    c_hline(c, mx + 8, my + 36, mw - 16, OP_SUBLINE);

    int total_rows = pidx->count + 1; /* 0 = NONE (Classic), 1..N = user patches */
    int ry = my + 40;
    const int row_h = 24, gap = 3;

    if (pidx->count == 0) {
        /* Row 0: NONE */
        bool sel = (ui->patch_picker_sel == 0);
        c_bevel_box(c, mx + 8, ry, mw - 16, row_h,
                    sel ? OP_SEL_HI : OP_BAND, sel ? OP_SEL_LO : OP_CARD_LO,
                    sel ? OP_GOLD : OP_SUBLINE, sel ? OP_GOLD_HI : OP_BAND_HI, OP_MODAL, false, 1);
        c_narrow(c, mx + 15, ry + 8, "NONE (CLASSIC STOCK ROM)", sel ? OP_SELTXT : OP_TEXT, sel);
        c_micro_badge(c, mx + mw - 58, ry + 6, 44, 11, "CLASSIC", OP_AMBER_BG, OP_LINE, OP_GOLD);

        c_bevel_box(c, mx + 8, ry + 30, mw - 16, 72, OP_CARD, OP_MODAL,
                    OP_SUBLINE, OP_BAND_HI, OP_SHADOW, false, 1);
        char empty_l[64];
        snprintf(empty_l, sizeof empty_l, "NO PATCHES FOUND IN %s", pdir_lbl);
        c_narrow_center(c, mx, mw, ry + 42, empty_l, OP_GOLD_HI, true);
        c_narrow_center(c, mx, mw, ry + 57, "SUPPLY YOUR OWN .IPS OR .BPS FILES THERE", OP_TEXT, false);
        c_narrow_center(c, mx, mw, ry + 70, "ZERO PATCHES PREWIRED OR BUNDLED", OP_DIM, false);
        c_narrow_center(c, mx, mw, ry + 83, "SOFT-PATCHED IN RAM · STOCK ROMS SAFE", OP_GREEN_HI, false);
    } else {
        for (int row = 0; row < 4 && (ui->patch_picker_top + row) < total_rows; row++) {
            int idx = ui->patch_picker_top + row;
            bool sel = (idx == ui->patch_picker_sel);
            if (sel) {
                c_bevel_box(c, mx + 8, ry, mw - 16, row_h, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, mx + 9, ry + 1, 2, row_h - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, mx + 8, ry, mw - 16, row_h, OP_BAND, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }

            if (idx == 0) {
                c_text8(c, mx + 15, ry + 4, "NONE (CLASSIC)", sel ? OP_SELTXT : OP_TEXT, true, 20);
                c_narrow(c, mx + 15, ry + 14,
                         is_gen ? "PLAY STOCK UNMODIFIED GENESIS ROM"
                                : (is_snes ? "PLAY STOCK UNMODIFIED SNES ROM"
                                           : "PLAY STOCK UNMODIFIED NES ROM"),
                         sel ? OP_GOLD_HI : OP_DIM, false);
                c_micro_badge(c, mx + mw - 60, ry + 6, 46, 11, "CLASSIC", OP_AMBER_BG, OP_LINE, OP_GOLD);
            } else {
                const online_patch_entry_t *pe = &pidx->items[idx - 1];
                char kbs[20], sub[64];
                format_patch_kb(pe->size, kbs, sizeof kbs);
                c_text8(c, mx + 15, ry + 4, pe->display_name, sel ? OP_SELTXT : OP_TEXT, true, 18);
                snprintf(sub, sizeof sub, "SHA: %.12s... \xc2\xb7 %s", pe->sha256, kbs);
                c_narrow_clipped(c, mx + 15, ry + 14, sub, sel ? OP_GOLD_HI : OP_DIM, false, 178);

                bool is_bps = (pe->format == ONLINE_PATCH_FMT_BPS);
                c_micro_badge(c, mx + mw - 84, ry + 6, 26, 11, is_bps ? "BPS" : "IPS",
                              OP_BLUE_BG, OP_PURPLE, OP_WHITE);
                c_micro_badge(c, mx + mw - 54, ry + 6, 40, 11, "VALID",
                              OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);
            }
            ry += row_h + gap;
        }
    }

    /* Bottom info strip */
    c_hline(c, mx + 8, my + mh - 36, mw - 16, OP_SUBLINE);
    if (ui->patch_picker_sel > 0 && ui->patch_picker_sel <= pidx->count) {
        const online_patch_entry_t *pe = &pidx->items[ui->patch_picker_sel - 1];
        char pinfo[80], kbs[20];
        format_patch_kb(pe->size, kbs, sizeof kbs);
        snprintf(pinfo, sizeof pinfo, "FILE: %.28s (%s) \xc2\xb7 %d/%d",
                 pe->filename, kbs, ui->patch_picker_sel, pidx->count);
        c_narrow_clipped(c, mx + 12, my + mh - 31, pinfo, OP_CYAN, false, mw - 24);
    } else {
        char phint[64];
        snprintf(phint, sizeof phint, "PICK ANY .IPS/.BPS FROM %s", pdir_lbl);
        c_narrow_center(c, mx, mw, my + mh - 31, phint, OP_DIM, false);
    }

    c_hline(c, mx + 10, my + mh - 18, mw - 20, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12, "UP/DN: BROWSE    A: SELECT    B: BACK", OP_GOLD, false);
}

static void draw_host_patch_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    const online_room_detail_t *rm = &ui->active_room;
    bool is_snes = !strcasecmp(rm->system, "snes");
    bool is_gen  = !strcasecmp(rm->system, "genesis");
    const int mx = 22, my = 34, mw = 276, mh = 168;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_PURPLE, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 22, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 24, mw - 4, OP_LINE);

    c_text8(c, mx + 10, my + 9, "DOWNLOAD HOST PATCH", OP_GOLD, true, -1);
    const char *fmt_s = !strcasecmp(rm->patch.format, "bps") ? "BPS" : "IPS";
    c_micro_badge(c, mx + mw - 72, my + 7, 26, 11, "MOD", OP_BLUE_BG, OP_PURPLE, OP_WHITE);
    c_micro_badge(c, mx + mw - 42, my + 7, 32, 11, fmt_s, OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);

    /* Highlighted HOST PATCH: <name> (<size> KB) banner */
    c_bevel_box(c, mx + 10, my + 30, mw - 20, 32, OP_BLUE_BG, OP_MODAL,
                OP_CYAN, OP_CYAN, OP_SHADOW, false, 1);
    char kbs[20], headline[96], shaline[80];
    format_patch_kb(rm->patch.size, kbs, sizeof kbs);
    snprintf(headline, sizeof headline, "HOST PATCH: %.22s (%s)",
             rm->patch.name[0] ? rm->patch.name : "PATCH.IPS", kbs);
    c_narrow_center(c, mx + 10, mw - 20, my + 36, headline, OP_SELTXT, true);
    snprintf(shaline, sizeof shaline, "SHA-256: %.12s... \xc2\xb7 <=256KB VERIFIED",
             rm->patch.sha256[0] ? rm->patch.sha256 : "000000000000");
    c_narrow_center(c, mx + 10, mw - 20, my + 49, shaline, OP_CYAN, false);

    /* Verification & safety assurances */
    c_draw_check(c, mx + 16, my + 69, OP_GREEN_HI);
    c_narrow(c, mx + 28, my + 70, "BASE ROM SHA-256 MATCHED (STOCK ROM SAFE)", OP_GREEN_HI, true);
    c_narrow_center(c, mx + 10, mw - 20, my + 82, "EPHEMERAL RELAY \xc2\xb7 NEVER STORED ON SERVER", OP_DIM, false);

    /* Optional save-to-SD toggle row */
    c_bevel_box(c, mx + 10, my + 95, mw - 20, 17, OP_BAND, OP_CARD_LO,
                OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
    c_narrow(c, mx + 16, my + 100,
             is_gen ? "[1] SAVE COPY TO SD:/PATCHES/GENESIS:"
                    : (is_snes ? "[1] SAVE COPY TO SD:/PATCHES/SNES:"
                               : "[1] SAVE COPY TO SD:/PATCHES/NES:"),
             OP_TEXT, false);
    c_micro_badge(c, mx + mw - 76, my + 98, 60, 11,
                  ui->host_patch_save_to_sd ? "ON (SAVE)" : "OFF (TEMP)",
                  ui->host_patch_save_to_sd ? OP_GREEN_BG : OP_AMBER_BG,
                  ui->host_patch_save_to_sd ? OP_GREEN : OP_LINE,
                  ui->host_patch_save_to_sd ? OP_GREEN_HI : OP_GOLD);

    /* Action buttons: [A] DOWNLOAD FROM HOST (TEMP)   [B] CANCEL */
    c_bevel_box(c, mx + 10, my + 118, 180, 22, OP_GREEN, OP_GREEN_BG,
                OP_GOLD_HI, OP_GOLD_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, mx + 10, 180, my + 125,
                    ui->host_patch_save_to_sd ? "[A] DOWNLOAD & SAVE PATCH"
                                              : "[A] DOWNLOAD FROM HOST (TEMP)",
                    OP_SELTXT, true);

    c_bevel_box(c, mx + 196, my + 118, 70, 22, OP_SELRED_HI, OP_SELRED,
                OP_RED, OP_RED_HI, OP_SHADOW, false, 1);
    c_narrow_center(c, mx + 196, 70, my + 125, "[B] CANCEL", OP_SELTXT, true);

    c_hline(c, mx + 10, my + mh - 18, mw - 20, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12, "A: DOWNLOAD (TEMP)   1: SAVE TOGGLE   B: CANCEL", OP_GOLD, false);
}

static void draw_add_friend_popup(const online_ui_t *ui, online_canvas_t *c)
{
    c_dim_backdrop(c);
    const bool tate = c->rot90;
    const int mx = tate ? 18 : 36;
    const int my = tate ? 48 : 24;
    const int mw = tate ? 204 : 248;
    const int mh = tate ? 220 : 192;
    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);
    c_text8(c, mx + 10, my + 8, "ADD FRIEND HANDLE", OP_GOLD, true, -1);

    c_recessed_well(c, mx + 12, my + 28, mw - 24, 16);
    c_text8(c, mx + 18, my + 32, ui->friend_buf, OP_SELTXT, true, 16);
    int flen = (int)strlen(ui->friend_buf);
    if (flen < 15 && ((ui->frame / 20u) & 1u) == 0u)
        c_fill(c, mx + 18 + flen * 8, my + 40, 7, 2, OP_GOLD_HI);

    c_narrow_center(c, mx, mw, my + 48, "EXAMPLE: CRT_KID#1092", OP_MUTED, false);

    const int kw  = tate ? 22 : 24;
    const int kh  = tate ? 20 : 18;
    const int gx0 = tate ? (mx + 7) : (mx + 20);
    const int gy0 = tate ? (my + 68) : (my + 60);
    const int stx = tate ? 24 : 26;
    const int sty = tate ? 22 : 21;
    for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 8; col++) {
            const char *k = TAG_GRID[r][col];
            if (r == 4 && col == 5) k = "#";
            int bx = gx0 + col * stx, by = gy0 + r * sty;
            bool sel = (r == ui->friend_r && col == ui->friend_c);
            c_fill(c, bx, by, kw, kh, sel ? OP_GOLD_HI : OP_SHADOW);
            c_vgrad(c, bx + (sel ? 2 : 0), by + (sel ? 2 : 0),
                    kw - (sel ? 4 : 0), kh - (sel ? 4 : 2),
                    sel ? OP_SEL_HI : OP_BAND_HI, sel ? OP_SEL_LO : OP_BAND_LO);
            if (strlen(k) == 1)
                c_text8(c, bx + (kw - 8) / 2, by + (kh - 8) / 2, k, sel ? OP_SELTXT : OP_TEXT, true, 1);
            else
                c_narrow_center(c, bx, kw, by + (kh - 7) / 2, k, OP_SELTXT, sel);
        }
    }
    c_hline(c, mx + 10, my + mh - 18, mw - 20, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12,
                    tate ? "A:PICK -:DEL +:ADD B:BACK" : "A: PICK  -: DEL  +: ADD  B: CANCEL",
                    OP_GOLD, false);
}

void online_ui_draw(const online_ui_t *ui, online_canvas_t *c)
{
    c->rot90 = online_ui_is_rot90(ui);
    online_canvas_reset_bounds(c);
    if (ui->screen == ONLINE_SCR_PAUSE) {
        online_draw_pause_screen(&ui->pause, c, true);
        return;
    }
    if (ui->screen == ONLINE_SCR_WAITING) {
        draw_waiting_room(ui, c);
    } else if (ui->screen == ONLINE_SCR_TAG_SETUP || ui->tab == ONLINE_TAB_PROFILE) {
        draw_tag_setup_screen(ui, c);
    } else if (ui->tab == ONLINE_TAB_CHAT) {
        draw_chat_common(ui, c, c->rot90);
    } else if (ui->tab == ONLINE_TAB_ONLINE) {
        draw_online_common(ui, c, c->rot90);
    } else if (ui->tab == ONLINE_TAB_FRIENDS) {
        draw_friends_screen(ui, c);
    } else {
        draw_lobbies_screen(ui, c);
    }

    if (ui->popup == ONLINE_POPUP_CODE) draw_code_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_HOST) draw_host_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_ADD_FRIEND) draw_add_friend_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_PATCH_PICKER) draw_patch_picker_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_HOST_PATCH) draw_host_patch_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_QUICKCHAT) draw_quickchat_popup(ui, c);
    else if (ui->popup == ONLINE_POPUP_OSK) draw_osk_popup(ui, c);
}

void online_ui_draw_host_popup_only(const online_ui_t *ui, online_canvas_t *c)
{
    c->rot90 = online_ui_is_rot90(ui);
    online_canvas_reset_bounds(c);
    draw_host_popup(ui, c);
}

/* --------------------- Lifecycle & Interactive Logic ----------------------- */

void online_ui_set_toast(online_ui_t *ui, const char *msg, bool is_err, int frames)
{
    snprintf(ui->toast, sizeof ui->toast, "%s", msg ? msg : "");
    ui->toast_is_err = is_err;
    ui->toast_timer = frames;
}

void online_ui_begin_tag_edit(online_ui_t *ui)
{
    snprintf(ui->edit_tag, sizeof ui->edit_tag, "%s", ui->profile.tag);
    ui->edit_color = ui->profile.color;
    ui->edit_icon = ui->profile.icon;
    ui->edit_region = ui->profile.region;
    ui->tag_focus = ONLINE_TAG_FOCUS_GRID;
    ui->grid_r = 4;
    ui->grid_c = 7; /* OK button highlighted ready to confirm */
}

void online_ui_set_tate_mode(online_ui_t *ui, bool tate_ui)
{
    if (!ui) return;
    ui->entered_from_tate = tate_ui;
    ui->sys_filter = tate_ui ? ONLINE_SYS_TATE : ONLINE_SYS_ALL;
    ui->tate_ui = tate_ui;
    ui->mod_filter = ONLINE_FILTER_ALL;
    ui->room_sel = 0;
    ui->room_top = 0;
    int first = find_first_oriented_rom(ui);
    if (first >= 0) ui->host_rom_idx = first;
    ui->host_patch_idx = -1;
}

void online_ui_init(online_ui_t *ui, bool sd_ok, const char *pad_label)
{
    memset(ui, 0, sizeof *ui);
    ui->sd_ok = sd_ok;
    snprintf(ui->pad_label, sizeof ui->pad_label, "%s",
             (pad_label && *pad_label) ? pad_label : "USB PAD");
    ui->host_delay = 2;
    ui->host_rollback = false; /* Lockstep default */
    ui->host_patch_idx = -1;
    ui->tate_ui = false;
    ui->entered_from_tate = false;
    ui->sys_filter = ONLINE_SYS_ALL;
    ui->mod_filter = ONLINE_FILTER_ALL;
    ui->server_ping_ms = 0;

    online_profile_defaults(&ui->profile);
    online_rom_index_init(&ui->roms);
    online_patch_index_init(&ui->patches);
    online_patch_index_init(&ui->snes_patches);
    online_patch_index_init(&ui->genesis_patches);
    if (sd_ok) {
        online_identity_load_or_create(&ui->identity, ONLINE_KEY_FILE, NULL);
        online_profile_load(&ui->profile, ONLINE_CFG_FILE);
        online_social_load(&ui->social, ONLINE_SOCIAL_FILE);
        online_rom_index_scan_all_online(&ui->roms);
        online_patch_index_scan_nes(&ui->patches);
        online_patch_index_scan_snes(&ui->snes_patches);
        online_patch_index_scan_genesis(&ui->genesis_patches);
        ui->total_sd_patches = online_patch_count_all_systems();
    } else {
        online_identity_load_or_create(&ui->identity, NULL, NULL);
    }

    online_client_init(&ui->client, ui->profile.server_url);
    online_ui_begin_tag_edit(ui);

    online_lounge_ring_init(&ui->lobby_chat, "lobby");
    online_lounge_ring_init(&ui->room_chat, "room");
    snprintf(ui->lounge_announcement, sizeof ui->lounge_announcement,
             "SCANLINE LOUNGE LIVE * PRESS L/R FOR CHAT");

    /* Initialize pause preview defaults */
    strcpy(ui->pause.title, "CONTRA");
    strcpy(ui->pause.peer_tag, "CRT_KID");
    strcpy(ui->pause.mode_label, "2P CO-OP");
    strcpy(ui->pause.net_label, "ROLLBACK 2F");
    ui->pause.ping_ms = 24;
}

void online_ui_free(online_ui_t *ui)
{
    if (ui->in_room && !ui->launch_ready && ui->authenticated && ui->active_room.id[0]) {
        online_client_leave(&ui->client, ui->active_room.id);
        ui->in_room = false;
    }
    online_client_net_down(&ui->client);
    online_rom_index_free(&ui->roms);
    online_patch_index_free(&ui->patches);
    online_patch_index_free(&ui->snes_patches);
    online_patch_index_free(&ui->genesis_patches);
}

void online_ui_open_host_for_game(online_ui_t *ui, enum core core, const char *title,
                                  const char *rom_path, const char *patch_path)
{
    if (!ui) return;
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
    ui->popup = ONLINE_POPUP_HOST;
    ui->host_patch_idx = -1;
    ui->host_patch_locked = false;
    memset(&ui->host_locked_rom, 0, sizeof ui->host_locked_rom);

    if (!rom_path || !*rom_path) {
        ui->host_rom_locked = false;
        int pick = find_first_rom_for_sys_filter(ui);
        ui->host_rom_idx = pick >= 0 ? pick : 0;
        ui->host_row = 0;
        return;
    }

    /* Locked-game Room Setup: resolve THIS exact ROM directly (NEVER falling back to roms[0] or NES). */
    ui->host_rom_locked = true;
    int found_rom = -1;
    for (int i = 0; i < ui->roms.count; i++) {
        if (!strcmp(ui->roms.items[i].path, rom_path)) {
            found_rom = i;
            break;
        }
    }
    if (found_rom >= 0) {
        online_rom_entry_ensure_sha(&ui->roms.items[found_rom]);
        ui->host_locked_rom = ui->roms.items[found_rom];
        if (title && *title)
            snprintf(ui->host_locked_rom.title, sizeof ui->host_locked_rom.title, "%s", title);
        ui->host_rom_idx = found_rom;
    } else {
        enum core eff_core = (core < CORES) ? core : online_infer_core_from_path(rom_path);
        online_rom_resolve_entry(&ui->host_locked_rom, eff_core, rom_path, title);
        int added = online_rom_index_add_entry(&ui->roms, eff_core, rom_path,
                                               ui->host_locked_rom.title);
        if (added >= 0) {
            if (ui->host_locked_rom.sha256[0]) {
                memcpy(ui->roms.items[added].sha256, ui->host_locked_rom.sha256, 65);
                ui->roms.items[added].size = ui->host_locked_rom.size;
                ui->roms.items[added].sha_state = 1;
            }
            ui->host_rom_idx = added;
        }
    }

    if (ui->host_locked_rom.core == ARCADE_TATE) {
        ui->entered_from_tate = true;
        ui->sys_filter = ONLINE_SYS_TATE;
        ui->tate_ui = true;
    } else {
        ui->entered_from_tate = false;
        ui->tate_ui = false;
        if (ui->sys_filter == ONLINE_SYS_TATE) ui->sys_filter = ONLINE_SYS_ALL;
    }

    if (ui->host_locked_rom.core != ARCADE && ui->host_locked_rom.core != ARCADE_TATE &&
        patch_path && *patch_path) {
        const online_patch_index_t *pidx = patches_for_core(ui, ui->host_locked_rom.core);
        for (int i = 0; i < pidx->count; i++) {
            if (!strcmp(pidx->items[i].path, patch_path)) {
                ui->host_patch_idx = i;
                ui->host_patch_locked = true;
                break;
            }
        }
    }

    /* Start cursor cleanly on CREATE ROOM & OPEN LOBBY with NO ROM-picker row! */
    ui->host_row = 5;
}

void online_ui_open_host_for_rom_and_patch(online_ui_t *ui, const char *rom_path,
                                           const char *patch_path)
{
    enum core inferred = (rom_path && *rom_path)
                         ? online_infer_core_from_path(rom_path)
                         : (ui && ui->tate_ui ? ARCADE_TATE : NES);
    online_ui_open_host_for_game(ui, inferred, NULL, rom_path, patch_path);
}

void online_ui_open_host_for_rom(online_ui_t *ui, const char *rom_path)
{
    online_ui_open_host_for_rom_and_patch(ui, rom_path, NULL);
}

static void online_ui_resolve_room_matches(online_ui_t *ui)
{
    if (!ui) return;
    for (int i = 0; i < ui->room_count; i++) {
        const online_room_summary_t *r = &ui->rooms[i];
        enum core rcore = core_from_system_str(r->system);
        if (r->rom_sha256[0])
            online_rom_index_match_room(&ui->roms, rcore, r->title, r->rom_sha256, false);
        if (r->is_modded && r->base_rom_sha256[0])
            online_rom_index_match_room(&ui->roms, rcore, r->title, r->base_rom_sha256, false);
    }
}

void online_ui_refresh_rooms(online_ui_t *ui)
{
    if (!ui->authenticated) return;
    int cnt = 0;
    /* Always fetch ALL live rooms (NES, SNES, GEN, ARC, TATE) so the unified dynamic
     * tab bar stays accurate across horizontal & TATE tabs and reconciles cleanly. */
    if (online_client_list_rooms_ex(&ui->client,
                                    "all",
                                    "all",
                                    ui->rooms, ONLINE_MAX_ROOMS, &cnt)) {
        ui->room_count = cnt;
        online_ui_reconcile_filters(ui);
        online_ui_resolve_room_matches(ui);
        int vis_count = online_ui_visible_rooms(ui, NULL);
        if (ui->room_sel >= vis_count) ui->room_sel = vis_count > 0 ? vis_count - 1 : 0;
        if (ui->room_top > ui->room_sel) ui->room_top = ui->room_sel;
        if (ui->client.last_rtt_ms > 0) ui->server_ping_ms = ui->client.last_rtt_ms;
    }
}

void online_ui_refresh_friends(online_ui_t *ui)
{
    if (!ui->authenticated) return;
    int fc = 0, bc = 0;
    if (online_client_list_friends(&ui->client, ui->social.friends, ONLINE_MAX_SOCIAL, &fc))
        ui->social.friend_count = fc;
    if (online_client_list_blocks(&ui->client, ui->social.blocks, ONLINE_MAX_SOCIAL, &bc))
        ui->social.block_count = bc;
    if (ui->sd_ok) online_social_save(&ui->social, ONLINE_SOCIAL_FILE);
}

bool online_ui_connect_and_refresh(online_ui_t *ui)
{
    online_health_t h;
    if (!online_client_health(&ui->client, &h)) {
        online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                             : "LOBBY SERVER OFFLINE", true, 240);
        ui->connected = false;
        ui->authenticated = false;
        return false;
    }
    ui->connected = true;
    ui->server_ping_ms = h.rtt_ms > 0 ? h.rtt_ms : 1;

    if (!online_client_auth(&ui->client, &ui->identity, &ui->profile)) {
        online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                             : "AUTH FAILED", true, 240);
        ui->authenticated = false;
        return false;
    }
    ui->authenticated = true;
    if (ui->sd_ok) online_profile_save(&ui->profile, ONLINE_CFG_FILE);
    online_ui_begin_tag_edit(ui);
    online_ui_refresh_rooms(ui);
    online_ui_refresh_friends(ui);
    online_ui_poll_lounge(ui);
    return true;
}

/* --------------------- Scanline Lounge v1 Networking & Actions ------------- */

static void lounge_push_local_sys(online_ui_t *ui, const char *text)
{
    if (!ui || !text || !*text) return;
    lounge_msg_t m;
    memset(&m, 0, sizeof m);
    m.id = 0;
    m.kind = LOUNGE_MSG_SYS;
    strcpy(m.nick, "sys");
    snprintf(m.text, sizeof m.text, "%s", text);
    online_lounge_ring_append(active_chat_ring_mut(ui), &m);
}

static const char *lounge_local_status(const online_ui_t *ui)
{
    if (ui->launch_ready) return "in_match";
    if (ui->in_room) return "hosting";
    return "lobby";
}

static const char *lounge_local_client_id(const online_ui_t *ui)
{
    if (ui->profile.player_id[0]) return ui->profile.player_id;
    if (ui->identity.pub_hex[0]) return ui->identity.pub_hex;
    return "wii-guest";
}

void online_ui_poll_lounge(online_ui_t *ui)
{
    if (!ui || !ui->connected) return;
    bool on_room = (ui->chat_on_room && ui->in_room && ui->active_room.id[0]);
    char ch_buf[40];
    if (on_room) snprintf(ch_buf, sizeof ch_buf, "room:%s", ui->active_room.id);
    else strcpy(ch_buf, "lobby");

    lounge_ring_t *ring = on_room ? &ui->room_chat : &ui->lobby_chat;
    if (strcmp(ring->channel, ch_buf) != 0) {
        online_lounge_ring_init(ring, ch_buf);
    }

    lounge_poll_req_t req;
    memset(&req, 0, sizeof req);
    req.channel = ch_buf;
    req.since = ring->next_id;
    req.nick = ui->profile.tag[0] ? ui->profile.tag : "PLAYER";
    req.status = lounge_local_status(ui);
    req.game = ui->in_room ? ui->active_room.title : "";
    req.room_id = ui->in_room ? ui->active_room.id : "";
    req.region = online_region_code(ui->profile.region);
    req.client_id = lounge_local_client_id(ui);

    int saved_timeout = ui->client.timeout_ms;
    ui->client.timeout_ms = 1800;
    lounge_poll_resp_t *resp = calloc(1, sizeof *resp);
    if (!resp) {
        ui->client.timeout_ms = saved_timeout;
        return;
    }
    bool ok = online_client_lounge_poll(&ui->client, &req, resp);
    ui->client.timeout_ms = saved_timeout;

    if (ok && resp->ok) {
        if (resp->announcement[0]) {
            snprintf(ui->lounge_announcement, sizeof ui->lounge_announcement, "%s", resp->announcement);
        }
        bool had_before = (ring->next_id > 0);
        int added = online_lounge_ring_merge(ring, resp->messages, resp->message_count, resp->next_id);
        if (had_before && added > 0 && ui->tab != ONLINE_TAB_CHAT) {
            ui->chat_unread += added;
            if (ui->chat_unread > 99) ui->chat_unread = 99;
        }
        int oc = resp->online_count;
        if (oc > ONLINE_LOUNGE_MAX_ONLINE) oc = ONLINE_LOUNGE_MAX_ONLINE;
        memcpy(ui->online_players, resp->online, (size_t)oc * sizeof(lounge_player_t));
        ui->online_player_count = oc;
        if (ui->online_sel >= ui->online_player_count)
            ui->online_sel = ui->online_player_count > 0 ? ui->online_player_count - 1 : 0;
        if (ui->online_top > ui->online_sel) ui->online_top = ui->online_sel;
    }
    free(resp);
}

void online_ui_lounge_heartbeat(online_ui_t *ui)
{
    if (!ui || !ui->connected) return;
    int saved_timeout = ui->client.timeout_ms;
    ui->client.timeout_ms = 1500;
    int oc = 0;
    online_client_lounge_heartbeat(&ui->client,
                                   ui->profile.tag[0] ? ui->profile.tag : "PLAYER",
                                   lounge_local_status(ui),
                                   ui->in_room ? ui->active_room.title : "",
                                   ui->in_room ? ui->active_room.id : "",
                                   online_region_code(ui->profile.region),
                                   lounge_local_client_id(ui),
                                   &oc);
    ui->client.timeout_ms = saved_timeout;
}

bool online_ui_is_typing(const online_ui_t *ui)
{
    return ui && (ui->chat_typing_cooldown > 0 || ui->popup == ONLINE_POPUP_OSK);
}

bool online_ui_send_chat_line(online_ui_t *ui, const char *raw_line, bool allow_network)
{
    if (!ui || !raw_line) return false;
    lounge_parsed_cmd_t cmd;
    if (!online_lounge_parse_command(raw_line, &cmd)) return false;

    bool on_room = (ui->chat_on_room && ui->in_room && ui->active_room.id[0]);
    char ch_buf[40];
    if (on_room) snprintf(ch_buf, sizeof ch_buf, "room:%s", ui->active_room.id);
    else strcpy(ch_buf, "lobby");
    lounge_ring_t *ring = on_room ? &ui->room_chat : &ui->lobby_chat;

    if (cmd.kind == LOUNGE_CMD_WHO) {
        char line[ONLINE_LOUNGE_TEXT_MAX];
        size_t pos = (size_t)snprintf(line, sizeof line, "ONLINE (%d): ", ui->online_player_count);
        for (int i = 0; i < ui->online_player_count && pos + 8 < sizeof line; i++) {
            pos += (size_t)snprintf(line + pos, sizeof line - pos, "%s%s",
                                    i ? ", " : "", ui->online_players[i].nick);
        }
        lounge_push_local_sys(ui, line);
        ui->chat_scroll = 0;
        return true;
    }

    if (cmd.kind == LOUNGE_CMD_MUTE) {
        if (!cmd.arg[0]) {
            lounge_push_local_sys(ui, "USAGE: /MUTE <NICK>");
            return false;
        }
        if (online_lounge_mute_add(&ui->mute_list, cmd.arg)) {
            char msg[64];
            snprintf(msg, sizeof msg, "MUTED %.24s LOCALLY", cmd.arg);
            lounge_push_local_sys(ui, msg);
            online_ui_set_toast(ui, msg, false, 150);
            return true;
        }
        lounge_push_local_sys(ui, "MUTE LIST FULL (MAX 16)");
        return false;
    }

    if (cmd.kind == LOUNGE_CMD_UNMUTE) {
        if (!cmd.arg[0]) {
            lounge_push_local_sys(ui, "USAGE: /UNMUTE <NICK>");
            return false;
        }
        if (online_lounge_mute_remove(&ui->mute_list, cmd.arg)) {
            char msg[64];
            snprintf(msg, sizeof msg, "UNMUTED %.24s", cmd.arg);
            lounge_push_local_sys(ui, msg);
            online_ui_set_toast(ui, msg, false, 150);
            return true;
        }
        lounge_push_local_sys(ui, "NICK NOT IN MUTE LIST");
        return false;
    }

    if (cmd.kind == LOUNGE_CMD_ANNOUNCE) {
        if (!cmd.arg[0]) {
            lounge_push_local_sys(ui, "USAGE: /ANNOUNCE <TEXT>");
            return false;
        }
        char key[128] = {0};
        if (!online_lounge_load_admin_key(ONLINE_LOUNGE_ADMIN_KEY_FILE, key, sizeof key)) {
            lounge_push_local_sys(ui, "ADMIN KEY MISSING (SD:/MENU240/LOUNGE-ADMIN.KEY)");
            online_ui_set_toast(ui, "NO ADMIN KEY ON SD", true, 180);
            return false;
        }
        if (allow_network && ui->connected) {
            if (!online_client_lounge_admin_announce(&ui->client, key, cmd.arg, true)) {
                memset(key, 0, sizeof key);
                online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                     : "ANNOUNCE REJECTED", true, 200);
                return false;
            }
            memset(key, 0, sizeof key);
            snprintf(ui->lounge_announcement, sizeof ui->lounge_announcement, "%s", cmd.arg);
            online_ui_poll_lounge(ui);
            online_ui_set_toast(ui, "ANNOUNCEMENT POSTED", false, 150);
            return true;
        }
        memset(key, 0, sizeof key);
        snprintf(ui->lounge_announcement, sizeof ui->lounge_announcement, "%s", cmd.arg);
        lounge_msg_t nm;
        memset(&nm, 0, sizeof nm);
        nm.kind = LOUNGE_MSG_NEWS;
        strcpy(nm.nick, "NEWS");
        snprintf(nm.text, sizeof nm.text, "%s", cmd.arg);
        online_lounge_ring_append(&ui->lobby_chat, &nm);
        return true;
    }

    if (cmd.kind == LOUNGE_CMD_UNKNOWN) {
        lounge_push_local_sys(ui, "COMMANDS: /NICK /ME /INVITE /WHO /MUTE /UNMUTE");
        return false;
    }

    const char *wire_kind = "chat";
    const char *wire_text = raw_line;
    const char *wire_room = ui->in_room ? ui->active_room.id : "";

    if (cmd.kind == LOUNGE_CMD_NICK) {
        if (!cmd.arg[0]) {
            lounge_push_local_sys(ui, "USAGE: /NICK <NAME>");
            return false;
        }
        wire_kind = "nick";
        wire_text = cmd.arg;
    } else if (cmd.kind == LOUNGE_CMD_ME) {
        if (!cmd.arg[0]) {
            lounge_push_local_sys(ui, "USAGE: /ME <ACTION>");
            return false;
        }
        wire_kind = "action";
        wire_text = cmd.arg;
    } else if (cmd.kind == LOUNGE_CMD_INVITE) {
        if (!ui->in_room && !cmd.arg[0]) {
            lounge_push_local_sys(ui, "HOST OR JOIN A ROOM BEFORE /INVITE");
            online_ui_set_toast(ui, "NOT IN A ROOM", true, 150);
            return false;
        }
        wire_kind = "invite";
        wire_text = cmd.arg[0] ? cmd.arg : "Join my room!";
    }

    if (allow_network && ui->connected) {
        lounge_msg_t sent;
        uint32_t next_id = 0;
        char renamed[20] = {0};
        if (!online_client_lounge_chat(&ui->client, ch_buf,
                                       ui->profile.tag[0] ? ui->profile.tag : "PLAYER",
                                       wire_kind, wire_text, wire_room,
                                       lounge_local_client_id(ui),
                                       &sent, &next_id, renamed, sizeof renamed)) {
            online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                 : "CHAT SEND FAILED", true, 180);
            return false;
        }
        if (cmd.kind == LOUNGE_CMD_NICK && renamed[0]) {
            snprintf(ui->profile.tag, sizeof ui->profile.tag, "%.15s", renamed);
            online_profile_rebuild_handle(&ui->profile);
            if (ui->sd_ok) online_profile_save(&ui->profile, ONLINE_CFG_FILE);
        }
        if (sent.text[0]) {
            online_lounge_ring_append(ring, &sent);
        }
        if (next_id > ring->next_id) ring->next_id = next_id;
        ui->chat_scroll = 0;
        return true;
    }

    /* Offline / demo local echo */
    lounge_msg_t local;
    memset(&local, 0, sizeof local);
    snprintf(local.nick, sizeof local.nick, "%s", ui->profile.tag[0] ? ui->profile.tag : "JOEL");
    if (cmd.kind == LOUNGE_CMD_NICK) {
        char old[20];
        snprintf(old, sizeof old, "%s", local.nick);
        snprintf(ui->profile.tag, sizeof ui->profile.tag, "%.15s", cmd.arg);
        online_profile_rebuild_handle(&ui->profile);
        local.kind = LOUNGE_MSG_SYS;
        strcpy(local.nick, "sys");
        snprintf(local.text, sizeof local.text, "%s is now known as %s", old, ui->profile.tag);
    } else if (cmd.kind == LOUNGE_CMD_ME) {
        local.kind = LOUNGE_MSG_ACTION;
        snprintf(local.text, sizeof local.text, "%s", cmd.arg);
    } else if (cmd.kind == LOUNGE_CMD_INVITE) {
        local.kind = LOUNGE_MSG_INVITE;
        snprintf(local.room_id, sizeof local.room_id, "%s", ui->in_room ? ui->active_room.id : "room01");
        snprintf(local.system, sizeof local.system, "%s", ui->in_room ? ui->active_room.system : "snes");
        snprintf(local.title, sizeof local.title, "%s", ui->in_room ? ui->active_room.title : "MY ROOM");
        snprintf(local.text, sizeof local.text, "INVITE %.32s: %.76s",
                 local.title, cmd.arg[0] ? cmd.arg : "Join my room!");
    } else {
        local.kind = LOUNGE_MSG_CHAT;
        snprintf(local.text, sizeof local.text, "%s", cmd.arg);
    }
    online_lounge_ring_append(ring, &local);
    ui->chat_scroll = 0;
    return true;
}

bool online_ui_autocomplete_chat(online_ui_t *ui)
{
    if (!ui) return false;
    int len = (int)strlen(ui->chat_input);
    int cur = ui->chat_cursor;
    if (cur < 0) cur = 0;
    if (cur > len) cur = len;

    int start = cur;
    while (start > 0 && ui->chat_input[start - 1] != ' ') start--;
    int tok_len = cur - start;
    if (tok_len <= 0) return false;

    const char *tok = ui->chat_input + start;
    char repl[40] = {0};

    if (tok[0] == '/' && start == 0) {
        static const char *const cmds[] = {
            "/nick ", "/me ", "/invite", "/who", "/mute ", "/unmute ", "/announce "
        };
        for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
            if (!strncasecmp(cmds[i], tok, (size_t)tok_len)) {
                snprintf(repl, sizeof repl, "%s", cmds[i]);
                break;
            }
        }
    } else if (tok[0] == '@') {
        const char *np = tok + 1;
        size_t nlen = (size_t)(tok_len - 1);
        for (int i = 0; i < ui->online_player_count; i++) {
            const char *cand = ui->online_players[i].nick;
            if (!cand[0]) continue;
            if (nlen == 0 || !strncasecmp(cand, np, nlen)) {
                snprintf(repl, sizeof repl, "@%s ", cand);
                break;
            }
        }
    }
    if (!repl[0]) return false;

    int rlen = (int)strlen(repl);
    int tail_len = len - cur;
    if (start + rlen + tail_len >= (int)sizeof ui->chat_input) return false;
    memmove(ui->chat_input + start + rlen, ui->chat_input + cur, (size_t)tail_len + 1);
    memcpy(ui->chat_input + start, repl, (size_t)rlen);
    ui->chat_cursor = start + rlen;
    return true;
}

static void chat_input_insert_char(online_ui_t *ui, char ch)
{
    if (!ui || (unsigned char)ch < 0x20 || (unsigned char)ch > 0x7E) return;
    int len = (int)strlen(ui->chat_input);
    if (len >= 120 || len + 1 >= (int)sizeof ui->chat_input) return;
    if (ui->chat_cursor < 0) ui->chat_cursor = 0;
    if (ui->chat_cursor > len) ui->chat_cursor = len;
    memmove(ui->chat_input + ui->chat_cursor + 1,
            ui->chat_input + ui->chat_cursor,
            (size_t)(len - ui->chat_cursor + 1));
    ui->chat_input[ui->chat_cursor++] = ch;
    ui->chat_typing_cooldown = 30;
}

static void chat_input_backspace(online_ui_t *ui)
{
    if (!ui) return;
    int len = (int)strlen(ui->chat_input);
    if (ui->chat_cursor > len) ui->chat_cursor = len;
    if (ui->chat_cursor <= 0) return;
    memmove(ui->chat_input + ui->chat_cursor - 1,
            ui->chat_input + ui->chat_cursor,
            (size_t)(len - ui->chat_cursor + 1));
    ui->chat_cursor--;
    ui->chat_typing_cooldown = 30;
}

static void chat_submit_current(online_ui_t *ui, bool allow_network)
{
    if (!ui || !ui->chat_input[0]) return;
    char line[ONLINE_LOUNGE_TEXT_MAX];
    snprintf(line, sizeof line, "%s", ui->chat_input);
    if (online_ui_send_chat_line(ui, line, allow_network)) {
        ui->chat_input[0] = 0;
        ui->chat_cursor = 0;
    }
}

static bool prepare_launch_handoff(online_ui_t *ui)
{
    online_room_detail_t *rm = &ui->active_room;
    if (!rm->has_launch || !ui->active_rom_path[0]) return false;

    if (rm->is_modded && ui->active_patch_path[0]) {
        rm->launch.is_modded = true;
        snprintf(rm->launch.patch_path, sizeof rm->launch.patch_path, "%s", ui->active_patch_path);
        rm->launch.patch_is_temp = ui->active_patch_is_temp;
        if (!rm->launch.patch_sha256[0] && rm->patch.sha256[0])
            snprintf(rm->launch.patch_sha256, sizeof rm->launch.patch_sha256, "%s", rm->patch.sha256);
        if (!rm->launch.base_rom_sha256[0] && rm->base_rom_sha256[0])
            snprintf(rm->launch.base_rom_sha256, sizeof rm->launch.base_rom_sha256, "%s", rm->base_rom_sha256);
    }

    char relay_ip[64];
    if (!online_client_resolve_ipv4(rm->launch.relay_host, relay_ip, sizeof relay_ip))
        snprintf(relay_ip, sizeof relay_ip, "%s", rm->launch.relay_host);

    if (!online_build_netplay_command(&ui->launch_cmd, ui->active_rom_path, &rm->launch, relay_ip)) {
        online_ui_set_toast(ui, "INVALID NETPLAY LAUNCH PARAMS", true, 240);
        return false;
    }
    if (ui->sd_ok)
        online_write_handoff_cfg(ONLINE_HANDOFF_FILE, ui->active_rom_path, &rm->launch, relay_ip);
    snprintf(ui->launch_rom_path, sizeof ui->launch_rom_path, "%s", ui->active_rom_path);
    ui->launch_ready = true;
    return true;
}

void online_ui_poll_waiting_room(online_ui_t *ui)
{
    if (!ui->in_room || !ui->authenticated || !ui->active_room.id[0]) return;
    online_room_detail_t updated;
    if (online_client_get_room(&ui->client, ui->active_room.id, &updated)) {
        ui->active_room = updated;
        if (ui->client.last_rtt_ms > 0) ui->server_ping_ms = ui->client.last_rtt_ms;
        if (ui->active_room.has_launch) {
            prepare_launch_handoff(ui);
        }
    } else if (ui->client.last_status == 404) {
        ui->in_room = false;
        ui->screen = ONLINE_SCR_LOBBIES;
        online_ui_set_toast(ui, "ROOM CLOSED BY HOST", true, 240);
        online_ui_refresh_rooms(ui);
    }
}

static void save_tag_changes(online_ui_t *ui, bool allow_network)
{
    if (strlen(ui->edit_tag) < ONLINE_TAG_MIN) {
        online_ui_set_toast(ui, "TAG NEEDS AT LEAST 3 CHARS", true, 180);
        return;
    }
    snprintf(ui->profile.tag, sizeof ui->profile.tag, "%s", ui->edit_tag);
    ui->profile.color = ui->edit_color;
    ui->profile.icon = ui->edit_icon;
    ui->profile.region = ui->edit_region;
    ui->profile.profile_set = true;
    online_profile_rebuild_handle(&ui->profile);

    if (allow_network && ui->authenticated) {
        if (!online_client_put_profile(&ui->client, &ui->profile)) {
            online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                 : "TAG REJECTED BY SERVER", true, 240);
            return;
        }
    }
    if (ui->sd_ok) online_profile_save(&ui->profile, ONLINE_CFG_FILE);
    online_ui_set_toast(ui, "PROFILE SAVED TO SD", false, 150);
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
}

static void attempt_join_by_code(online_ui_t *ui, const char *code, bool allow_network)
{
    if (strlen(code) != 4) {
        online_ui_set_toast(ui, "ENTER 4-CHAR ROOM CODE", true, 180);
        return;
    }
    if (!allow_network || !ui->authenticated) {
        online_ui_set_toast(ui, "NOT CONNECTED TO LOBBY SERVER", true, 180);
        return;
    }
    /* Probe first with first oriented local ROM (or zeros); if 409 rom_mismatch returns expected_rom_sha256,
       auto-locate matching ROM in SD index and join immediately! */
    int first_rom = find_first_oriented_rom(ui);
    const char *probe_sha = (first_rom >= 0 && ui->roms.items[first_rom].sha256[0])
        ? ui->roms.items[first_rom].sha256
        : "0000000000000000000000000000000000000000000000000000000000000000";
    online_room_detail_t rm;
    online_join_mismatch_t mm;
    if (online_client_join_room(&ui->client, code, true, probe_sha, &rm, &mm)) {
        bool rm_tate = room_detail_is_tate(&rm);
        if (rm_tate) {
            ui->sys_filter = ONLINE_SYS_TATE;
            ui->tate_ui = true;
        } else {
            ui->tate_ui = false;
            if (ui->sys_filter == ONLINE_SYS_TATE) ui->sys_filter = ONLINE_SYS_ALL;
        }
        ui->active_room = rm;
        ui->in_room = true;
        const online_rom_entry_t *m = online_rom_index_find_sha(&ui->roms, rm.rom_sha256);
        const online_rom_entry_t *bm = rm.is_modded ? online_rom_index_find_sha(&ui->roms, rm.base_rom_sha256) : NULL;
        snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", m ? m->path : (bm ? bm->path : ""));
        ui->base_rom_verified = (m != NULL || bm != NULL);
        ui->rom_verified = (m != NULL);
        ui->popup = (rm.is_modded && !ui->rom_verified && ui->base_rom_verified)
                    ? ONLINE_POPUP_HOST_PATCH : ONLINE_POPUP_NONE;
        ui->screen = ONLINE_SCR_WAITING;
        return;
    }
    if (mm.is_mismatch && mm.expected_rom_sha256[0]) {
        const online_rom_entry_t *m = online_rom_index_find_sha(&ui->roms, mm.expected_rom_sha256);
        if (m && online_client_join_room(&ui->client, code, true, m->sha256, &rm, &mm)) {
            bool rm_tate = room_detail_is_tate(&rm);
            if (rm_tate) {
                ui->sys_filter = ONLINE_SYS_TATE;
                ui->tate_ui = true;
            } else {
                ui->tate_ui = false;
                if (ui->sys_filter == ONLINE_SYS_TATE) ui->sys_filter = ONLINE_SYS_ALL;
            }
            ui->active_room = rm;
            ui->in_room = true;
            snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", m->path);
            ui->base_rom_verified = true;
            ui->rom_verified = true;
            ui->popup = ONLINE_POPUP_NONE;
            ui->screen = ONLINE_SCR_WAITING;
            return;
        }
        if (mm.is_modded && mm.expected_base_rom_sha256[0]) {
            const online_rom_entry_t *bm = online_rom_index_find_sha(&ui->roms, mm.expected_base_rom_sha256);
            if (bm && online_client_join_room_ex(&ui->client, code, true, NULL, bm->sha256, &rm, &mm)) {
                ui->tate_ui = room_detail_is_tate(&rm);
                if (ui->tate_ui) ui->sys_filter = ONLINE_SYS_TATE;
                else if (ui->sys_filter == ONLINE_SYS_TATE) ui->sys_filter = ONLINE_SYS_ALL;
                ui->active_room = rm;
                ui->in_room = true;
                snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", bm->path);
                ui->base_rom_verified = true;
                ui->rom_verified = false;
                ui->active_patch_path[0] = 0;
                ui->host_patch_save_to_sd = false;
                ui->popup = ONLINE_POPUP_HOST_PATCH;
                ui->screen = ONLINE_SCR_WAITING;
                return;
            }
        }
        char msg[64];
        snprintf(msg, sizeof msg, "NO MATCHING ROM FOR %.24s", mm.title[0] ? mm.title : code);
        online_ui_set_toast(ui, msg, true, 240);
        ui->popup = ONLINE_POPUP_NONE;
        return;
    }
    online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg : "JOIN FAILED", true, 240);
    ui->popup = ONLINE_POPUP_NONE;
}

static void handle_code_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) { ui->popup = ONLINE_POPUP_NONE; return; }
    if (keys & OK_MINUS) {
        size_t n = strlen(ui->code_buf);
        if (n > 0) ui->code_buf[n - 1] = 0;
        return;
    }
    if (keys & OK_PLUS) {
        attempt_join_by_code(ui, ui->code_buf, allow_network);
        return;
    }
    if (keys & OK_UP) ui->code_r = (ui->code_r + 4) % 5;
    if (keys & OK_DOWN) ui->code_r = (ui->code_r + 1) % 5;
    if (keys & OK_LEFT) ui->code_c = (ui->code_c + 7) % 8;
    if (keys & OK_RIGHT) ui->code_c = (ui->code_c + 1) % 8;
    if (ui->code_r == 4 && !CODE_GRID[4][ui->code_c][0]) {
        ui->code_c = (keys & OK_LEFT) ? 0 : 6;
    }
    if (keys & OK_A) {
        const char *k = CODE_GRID[ui->code_r][ui->code_c];
        if (!strcmp(k, "CLR")) ui->code_buf[0] = 0;
        else if (!strcmp(k, "DEL")) {
            size_t n = strlen(ui->code_buf);
            if (n > 0) ui->code_buf[n - 1] = 0;
        } else if (!strcmp(k, "GO")) {
            attempt_join_by_code(ui, ui->code_buf, allow_network);
        } else if (k[0]) {
            size_t n = strlen(ui->code_buf);
            if (n < 4) { ui->code_buf[n] = k[0]; ui->code_buf[n + 1] = 0; }
        }
    }
}

static void handle_patch_picker_popup(online_ui_t *ui, int keys)
{
    const online_patch_index_t *pidx = patches_for_core(ui, host_selected_core(ui));
    int total = pidx->count + 1;
    if (keys & OK_B) {
        ui->popup = ONLINE_POPUP_HOST;
        return;
    }
    if ((keys & OK_UP) && total > 0) {
        ui->patch_picker_sel = (ui->patch_picker_sel + total - 1) % total;
    } else if ((keys & OK_DOWN) && total > 0) {
        ui->patch_picker_sel = (ui->patch_picker_sel + 1) % total;
    } else if (keys & OK_A) {
        ui->host_patch_idx = ui->patch_picker_sel - 1; /* -1 for NONE, 0..N-1 for user patch */
        ui->popup = ONLINE_POPUP_HOST;
        return;
    }
    if (ui->patch_picker_sel < ui->patch_picker_top) ui->patch_picker_top = ui->patch_picker_sel;
    if (ui->patch_picker_sel >= ui->patch_picker_top + 4) ui->patch_picker_top = ui->patch_picker_sel - 3;
}

static void handle_host_patch_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        ui->popup = ONLINE_POPUP_NONE;
        if (allow_network && ui->authenticated && ui->active_room.id[0])
            online_client_leave(&ui->client, ui->active_room.id);
        ui->in_room = false;
        ui->screen = ONLINE_SCR_LOBBIES;
        if (allow_network) online_ui_refresh_rooms(ui);
        online_ui_set_toast(ui, "PATCH DOWNLOAD CANCELLED", false, 150);
        return;
    }
    if (keys & OK_ONE) {
        ui->host_patch_save_to_sd = !ui->host_patch_save_to_sd;
        return;
    }
    if (keys & OK_A) {
        if (!allow_network || !ui->authenticated || !ui->active_room.id[0]) {
            online_ui_set_toast(ui, "DEMO MODE - CONNECT SERVER TO DOWNLOAD", false, 180);
            ui->popup = ONLINE_POPUP_NONE;
            return;
        }
        const online_room_detail_t *rm = &ui->active_room;
        if (!ui->active_rom_path[0] || !rm->patch.present) {
            online_ui_set_toast(ui, "BASE ROM NOT FOUND ON SD", true, 200);
            return;
        }

        uint8_t *patch_buf = malloc(ONLINE_PATCH_MAX_SIZE);
        if (!patch_buf) {
            online_ui_set_toast(ui, "OUT OF MEMORY FOR PATCH", true, 200);
            return;
        }
        size_t patch_len = 0;
        if (!online_client_download_room_patch(&ui->client, rm->id, patch_buf,
                                               ONLINE_PATCH_MAX_SIZE, &patch_len)) {
            free(patch_buf);
            online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                 : "HOST PATCH DOWNLOAD FAILED", true, 240);
            return;
        }

        online_patch_info_t pinfo;
        if (!online_patch_validate(patch_buf, patch_len, &pinfo) ||
            strcasecmp(pinfo.sha256, rm->patch.sha256) != 0) {
            free(patch_buf);
            online_ui_set_toast(ui, "REJECTED INVALID OR MISMATCHED PATCH", true, 240);
            return;
        }

        enum core rcore = core_from_system_str(rm->system);
        uint8_t *base_buf = NULL, *patched_buf = NULL;
        size_t base_len = 0, patched_len = 0;
        char base_sha[65], patch_sha[65], patched_sha[65];
        if (!online_rom_read_canonical_for_core(rcore, ui->active_rom_path,
                                                &base_buf, &base_len, NULL)) {
            free(patch_buf);
            online_ui_set_toast(ui, "FAILED TO READ BASE ROM", true, 240);
            return;
        }
        bool applied = online_patch_apply(base_buf, base_len, patch_buf, patch_len,
                                          &patched_buf, &patched_len,
                                          base_sha, patch_sha, patched_sha);
        free(base_buf);
        free(patched_buf);
        if (!applied ||
            strcasecmp(base_sha, rm->base_rom_sha256) != 0 ||
            strcasecmp(patched_sha, rm->rom_sha256) != 0) {
            free(patch_buf);
            online_ui_set_toast(ui, "PATCHED ROM SHA-256 MISMATCH", true, 240);
            return;
        }

        const char *temp_path = (pinfo.format == ONLINE_PATCH_FMT_BPS)
                                ? ONLINE_PATCH_TEMP_BPS : ONLINE_PATCH_TEMP_IPS;
        if (ui->sd_ok && !online_patch_write_file(temp_path, patch_buf, patch_len)) {
            free(patch_buf);
            online_ui_set_toast(ui, "FAILED TO WRITE TEMP PATCH", true, 240);
            return;
        }
        snprintf(ui->active_patch_path, sizeof ui->active_patch_path, "%s", temp_path);
        ui->active_patch_is_temp = true;

        if (ui->sd_ok && ui->host_patch_save_to_sd) {
            char safe_name[64];
            const char *save_dir = (rcore == GENESIS) ? ONLINE_PATCH_GENESIS_DIR
                                                      : ((rcore == SNES) ? ONLINE_PATCH_SNES_DIR
                                                                         : ONLINE_PATCH_DIR);
            if (online_patch_sanitize_name(rm->patch.name, safe_name, sizeof safe_name)) {
                char save_path[ROM_PATH];
                if (snprintf(save_path, sizeof save_path, "%s/%s", save_dir, safe_name) < (int)sizeof save_path) {
                    if (online_patch_write_file(save_path, patch_buf, patch_len)) {
                        snprintf(ui->active_patch_path, sizeof ui->active_patch_path, "%s", save_path);
                        ui->active_patch_is_temp = false;
                        if (rcore == GENESIS) {
                            online_patch_index_free(&ui->genesis_patches);
                            online_patch_index_scan_genesis(&ui->genesis_patches);
                        } else if (rcore == SNES) {
                            online_patch_index_free(&ui->snes_patches);
                            online_patch_index_scan_snes(&ui->snes_patches);
                        } else {
                            online_patch_index_free(&ui->patches);
                            online_patch_index_scan_nes(&ui->patches);
                        }
                    }
                }
            }
        }
        free(patch_buf);

        online_room_detail_t confirmed;
        if (!online_client_confirm_room_patch(&ui->client, rm->id, patched_sha, &confirmed)) {
            online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                 : "PATCH CONFIRM FAILED", true, 240);
            return;
        }
        ui->active_room = confirmed;
        ui->rom_verified = true;
        ui->popup = ONLINE_POPUP_NONE;
        online_ui_set_toast(ui, ui->active_patch_is_temp
                                ? "HOST PATCH VERIFIED (TEMP) - READY UP!"
                                : (rcore == GENESIS ? "PATCH SAVED TO SD:/PATCHES/GENESIS!"
                                   : (rcore == SNES ? "PATCH SAVED TO SD:/PATCHES/SNES - READY!"
                                                    : "PATCH SAVED TO SD:/PATCHES/NES - READY!")),
                            false, 200);
    }
}

static void handle_host_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        ui->popup = ONLINE_POPUP_NONE;
        ui->host_rom_locked = false;
        ui->host_patch_locked = false;
        return;
    }
    int vis_rows[6];
    int n_vis = online_ui_host_visible_rows(ui, vis_rows);
    int pos = n_vis - 1;
    for (int i = 0; i < n_vis; i++) {
        if (vis_rows[i] == ui->host_row) { pos = i; break; }
    }
    if (n_vis > 0) ui->host_row = vis_rows[pos];
    if ((keys & OK_UP) && n_vis > 0)
        ui->host_row = vis_rows[(pos + n_vis - 1) % n_vis];
    if ((keys & OK_DOWN) && n_vis > 0)
        ui->host_row = vis_rows[(pos + 1) % n_vis];
    if (keys & (OK_LEFT | OK_RIGHT)) {
        int d = (keys & OK_RIGHT) ? 1 : -1;
        if (ui->host_row == 0 && !ui->host_rom_locked && ui->roms.count > 0) {
            enum core prev_core = host_selected_core(ui);
            int next_idx = find_next_oriented_rom(ui, ui->host_rom_idx, d);
            if (next_idx >= 0) ui->host_rom_idx = next_idx;
            if (host_selected_core(ui) != prev_core) ui->host_patch_idx = -1;
        } else if (ui->host_row == 1 && !ui->host_patch_locked) {
            enum core hc = host_selected_core(ui);
            if (hc != ARCADE && hc != ARCADE_TATE) {
                const online_patch_index_t *pidx = patches_for_core(ui, hc);
                int span = pidx->count + 1;
                int cur = ui->host_patch_idx + 1; /* 0..pidx->count */
                cur = (cur + span + d) % span;
                ui->host_patch_idx = cur - 1;
            }
        }
        else if (ui->host_row == 2) ui->host_private = !ui->host_private;
        else if (ui->host_row == 3) ui->host_rollback = !ui->host_rollback;
        else if (ui->host_row == 4) {
            ui->host_delay += d;
            if (ui->host_delay < 1) ui->host_delay = 6;
            if (ui->host_delay > 6) ui->host_delay = 1;
        }
    }
    if ((keys & OK_A) && ui->host_row == 1 && !ui->host_patch_locked) {
        enum core hc = host_selected_core(ui);
        if (hc != ARCADE && hc != ARCADE_TATE) {
            ui->patch_picker_sel = ui->host_patch_idx + 1;
            ui->patch_picker_top = ui->patch_picker_sel >= 4 ? ui->patch_picker_sel - 3 : 0;
            ui->popup = ONLINE_POPUP_PATCH_PICKER;
        }
        return;
    }
    if (((keys & OK_A) && ui->host_row == 5) || (keys & OK_PLUS)) {
        online_rom_entry_t *rom = host_selected_rom_mut(ui);
        if (!rom) {
            online_ui_set_toast(ui, ui->tate_ui ? "NO TATE ZIPS FOUND ON SD"
                                                : "NO ONLINE ROMS FOUND ON SD", true, 240);
            return;
        }
        bool is_arc_core = (rom->core == ARCADE || rom->core == ARCADE_TATE);
        const online_patch_index_t *pidx = patches_for_core(ui, rom->core);
        const online_patch_entry_t *pat = (!is_arc_core && ui->host_patch_idx >= 0 && ui->host_patch_idx < pidx->count)
                                          ? &pidx->items[ui->host_patch_idx] : NULL;
        if (!allow_network || !ui->authenticated) {
            online_ui_set_toast(ui, "SERVER OFFLINE - CANNOT HOST", true, 240);
            return;
        }

        online_create_room_req_t req;
        memset(&req, 0, sizeof req);
        strcpy(req.visibility, ui->host_private ? "private" : "public");
        if (rom->core == ARCADE_TATE) {
            const char *aeng = rom->engine[0] ? rom->engine : online_arcade_engine_for_path(ARCADE_TATE, rom->path);
            strcpy(req.system, "tate");
            snprintf(req.engine, sizeof req.engine, "%s", aeng ? aeng : "fbalpha2012");
            strcpy(req.orientation, "tate");
        } else if (rom->core == ARCADE) {
            const char *aeng = rom->engine[0] ? rom->engine : online_arcade_engine_for_path(ARCADE, rom->path);
            strcpy(req.system, "arcade");
            snprintf(req.engine, sizeof req.engine, "%s", aeng ? aeng : "fbalpha2012");
            strcpy(req.orientation, "horizontal");
        } else if (rom->core == GENESIS) {
            strcpy(req.system, "genesis");
            strcpy(req.engine, "genplus-gx");
            strcpy(req.orientation, "horizontal");
        } else if (rom->core == SNES) {
            strcpy(req.system, "snes");
            strcpy(req.engine, "snes9xgx");
            strcpy(req.orientation, "horizontal");
        } else {
            strcpy(req.system, "nes");
            strcpy(req.engine, "fceugx");
            strcpy(req.orientation, "horizontal");
        }
        snprintf(req.title, sizeof req.title, "%.63s", rom->title);
        snprintf(req.region, sizeof req.region, "%s", online_region_code(ui->profile.region));
        strcpy(req.video_timing, "ntsc");
        strcpy(req.mode, ui->host_rollback ? "rollback" : "lockstep");
        req.delay = ui->host_delay;

        uint8_t *staged_patch = NULL;
        size_t staged_len = 0;

        if (pat) {
            if (pat->size > ONLINE_PATCH_MAX_SIZE) {
                online_ui_set_toast(ui, "ONLINE PATCH MAX 256 KB", true, 240);
                return;
            }
            char base_sha[65], patch_sha[65], patched_sha[65];
            online_patch_info_t pinfo;
            if (!online_patch_compute_hashes_for_core(rom->core, rom->path, pat->path,
                                                      base_sha, patch_sha, patched_sha, &pinfo)) {
                online_ui_set_toast(ui, "PATCH FAILED / BPS CRC MISMATCH", true, 240);
                return;
            }
            if (!online_patch_read_file(pat->path, &staged_patch, &staged_len, NULL)) {
                online_ui_set_toast(ui, "COULD NOT READ PATCH FILE", true, 240);
                return;
            }
            req.is_modded = true;
            snprintf(req.base_rom_sha256, sizeof req.base_rom_sha256, "%s", base_sha);
            snprintf(req.rom_sha256, sizeof req.rom_sha256, "%s", patched_sha);
            req.patch.present = true;
            snprintf(req.patch.name, sizeof req.patch.name, "%s", pat->filename);
            snprintf(req.patch.format, sizeof req.patch.format, "%s", online_patch_fmt_name(pinfo.format));
            req.patch.size = pinfo.size;
            snprintf(req.patch.sha256, sizeof req.patch.sha256, "%s", patch_sha);
        } else {
            if (!online_rom_entry_ensure_sha(rom)) {
                online_ui_set_toast(ui, "FAILED TO HASH ROM ON SD", true, 240);
                return;
            }
            snprintf(req.rom_sha256, sizeof req.rom_sha256, "%s", rom->sha256);
        }

        online_room_detail_t created;
        if (online_client_create_room(&ui->client, &req, &created)) {
            if (staged_patch && staged_len > 0) {
                online_room_detail_t updated;
                if (online_client_upload_room_patch(&ui->client, created.id,
                                                    staged_patch, staged_len, &updated)) {
                    created = updated;
                }
            }
            free(staged_patch);
            ui->active_room = created;
            ui->in_room = true;
            ui->tate_ui = room_detail_is_tate(&created);
            if (ui->tate_ui) ui->sys_filter = ONLINE_SYS_TATE;
            snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", rom->path);
            snprintf(ui->active_patch_path, sizeof ui->active_patch_path, "%s", pat ? pat->path : "");
            ui->active_patch_is_temp = false;
            ui->base_rom_verified = true;
            ui->rom_verified = true;
            ui->popup = ONLINE_POPUP_NONE;
            ui->host_rom_locked = false;
            ui->host_patch_locked = false;
            ui->screen = ONLINE_SCR_WAITING;
        } else {
            free(staged_patch);
            online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                 : "CREATE ROOM FAILED", true, 240);
        }
    } else if ((keys & OK_A) && ui->host_row < 5) {
        if (ui->host_row == 2) ui->host_private = !ui->host_private;
        else if (ui->host_row == 3) ui->host_rollback = !ui->host_rollback;
        else ui->host_row = 5;
    }
}

static void handle_add_friend_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) { ui->popup = ONLINE_POPUP_NONE; return; }
    if (keys & OK_MINUS) {
        size_t n = strlen(ui->friend_buf);
        if (n > 0) ui->friend_buf[n - 1] = 0;
        return;
    }
    if (keys & OK_UP) ui->friend_r = (ui->friend_r + 4) % 5;
    if (keys & OK_DOWN) ui->friend_r = (ui->friend_r + 1) % 5;
    if (keys & OK_LEFT) ui->friend_c = (ui->friend_c + 7) % 8;
    if (keys & OK_RIGHT) ui->friend_c = (ui->friend_c + 1) % 8;

    bool submit = (keys & OK_PLUS) != 0;
    if (keys & OK_A) {
        const char *k = TAG_GRID[ui->friend_r][ui->friend_c];
        if (ui->friend_r == 4 && ui->friend_c == 5) k = "#";
        if (!strcmp(k, "DEL")) {
            size_t n = strlen(ui->friend_buf);
            if (n > 0) ui->friend_buf[n - 1] = 0;
        } else if (!strcmp(k, "OK")) {
            submit = true;
        } else {
            size_t n = strlen(ui->friend_buf);
            if (n < 15) { ui->friend_buf[n] = k[0]; ui->friend_buf[n + 1] = 0; }
        }
    }
    if (submit) {
        if (allow_network && ui->authenticated && ui->friend_buf[0]) {
            if (online_client_add_friend(&ui->client, ui->friend_buf)) {
                online_ui_refresh_friends(ui);
                online_ui_set_toast(ui, "FRIEND ADDED", false, 180);
            } else {
                online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                                     : "PLAYER NOT FOUND", true, 200);
            }
        }
        ui->popup = ONLINE_POPUP_NONE;
    }
}

static void attempt_join_room_summary(online_ui_t *ui, const online_room_summary_t *r, bool allow_network)
{
    if (!ui || !r) return;
    if (r->players >= r->max_players && r->max_players > 0) {
        online_ui_set_toast(ui, "ROOM IS FULL (2/2)", true, 150);
        return;
    }
    enum core rcore = core_from_system_str(r->system);
    const online_patch_index_t *pidx = patches_for_core(ui, rcore);
    const online_rom_entry_t *m = online_rom_index_match_room(&ui->roms, rcore, r->title, r->rom_sha256, true);
    if (!m) m = online_rom_index_find_sha(&ui->roms, r->rom_sha256);
    const online_rom_entry_t *bm =
        (r->is_modded && r->base_rom_sha256[0])
            ? online_rom_index_match_room(&ui->roms, rcore, r->title, r->base_rom_sha256, true)
            : NULL;
    if (!bm && r->is_modded && r->base_rom_sha256[0])
        bm = online_rom_index_find_sha(&ui->roms, r->base_rom_sha256);
    const online_patch_entry_t *lp =
        (r->is_modded && r->patch.present)
            ? online_patch_index_find_sha(pidx, r->patch.sha256)
            : NULL;

    if (!m && !bm) {
        online_ui_set_toast(ui,
                            r->is_modded ? "NO MATCHING BASE ROM ON SD"
                                         : (rcore == ARCADE_TATE ? "NO MATCHING TATE ZIP ON SD"
                                            : (rcore == ARCADE ? "NO MATCHING ARCADE ZIP ON SD"
                                            : (rcore == GENESIS ? "NO MATCHING GENESIS ROM ON SD"
                                            : (rcore == SNES ? "NO MATCHING SNES ROM ON SD"
                                                             : "NO MATCHING NES ROM ON SD")))),
                            true, 180);
        return;
    }
    if (!allow_network || !ui->authenticated) {
        online_ui_set_toast(ui, "SERVER OFFLINE", true, 180);
        return;
    }

    const char *send_rom_sha = m ? m->sha256 : NULL;
    const char *send_base_sha = bm ? bm->sha256 : NULL;
    char computed_patched_sha[65] = {0};

    if (!m && bm && lp) {
        if (online_patch_compute_hashes_for_core(rcore, bm->path, lp->path,
                                                 NULL, NULL, computed_patched_sha, NULL) &&
            !strcasecmp(computed_patched_sha, r->rom_sha256)) {
            send_rom_sha = computed_patched_sha;
        }
    }

    online_room_detail_t joined;
    online_join_mismatch_t mm;
    if (online_client_join_room_ex(&ui->client, r->id, false, send_rom_sha, send_base_sha, &joined, &mm)) {
        ui->active_room = joined;
        ui->in_room = true;
        ui->tate_ui = room_detail_is_tate(&joined);
        if (ui->tate_ui) ui->sys_filter = ONLINE_SYS_TATE;
        snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s",
                 m ? m->path : (bm ? bm->path : ""));
        ui->base_rom_verified = true;
        ui->host_patch_save_to_sd = false;
        if (send_rom_sha && !strcasecmp(send_rom_sha, joined.rom_sha256)) {
            ui->rom_verified = true;
            snprintf(ui->active_patch_path, sizeof ui->active_patch_path, "%s",
                     (!m && lp) ? lp->path : "");
            ui->active_patch_is_temp = false;
            ui->popup = ONLINE_POPUP_NONE;
        } else {
            ui->rom_verified = false;
            ui->active_patch_path[0] = 0;
            ui->active_patch_is_temp = false;
            ui->popup = ONLINE_POPUP_HOST_PATCH;
        }
        ui->screen = ONLINE_SCR_WAITING;
    } else {
        online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                             : "JOIN FAILED", true, 200);
    }
}

static void jump_to_room_id(online_ui_t *ui, const char *room_id, const char *fallback_title,
                            bool allow_network)
{
    if (!ui || !room_id || !*room_id) return;

    int found = -1;
    for (int i = 0; i < ui->room_count; i++) {
        if (!strcmp(ui->rooms[i].id, room_id) || !strcasecmp(ui->rooms[i].code, room_id)) {
            found = i;
            break;
        }
    }
    if (found < 0 && allow_network && ui->authenticated) {
        online_ui_refresh_rooms(ui);
        for (int i = 0; i < ui->room_count; i++) {
            if (!strcmp(ui->rooms[i].id, room_id) || !strcasecmp(ui->rooms[i].code, room_id)) {
                found = i;
                break;
            }
        }
    }

    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ROOMS;
    ui->chat_focus_history = false;

    if (found >= 0) {
        const online_room_summary_t *r = &ui->rooms[found];
        bool is_tate = room_is_tate(r);
        ui->sys_filter = is_tate ? ONLINE_SYS_TATE : ONLINE_SYS_ALL;
        ui->mod_filter = ONLINE_FILTER_ALL;
        ui->tate_ui = online_ui_is_rot90(ui);

        int vis_idx[ONLINE_MAX_ROOMS];
        int vis_cnt = build_visible_rooms(ui, vis_idx);
        for (int v = 0; v < vis_cnt; v++) {
            if (vis_idx[v] == found) {
                ui->room_sel = v;
                int rows = ui->tate_ui ? 5 : 4;
                ui->room_top = v >= rows ? (v - rows + 1) : 0;
                break;
            }
        }

        if (allow_network && ui->authenticated) {
            attempt_join_room_summary(ui, r, true);
        } else {
            char msg[64];
            snprintf(msg, sizeof msg, "JOIN ROOM: %.28s [%s]",
                     r->title[0] ? r->title : (fallback_title ? fallback_title : "ROOM"),
                     r->code[0] ? r->code : "LIVE");
            online_ui_set_toast(ui, msg, false, 180);
        }
        return;
    }

    /* Private / unlisted room invite by room_id */
    if (allow_network && ui->authenticated) {
        int first_rom = find_first_oriented_rom(ui);
        const char *probe_sha = (first_rom >= 0 && ui->roms.items[first_rom].sha256[0])
            ? ui->roms.items[first_rom].sha256
            : "0000000000000000000000000000000000000000000000000000000000000000";
        online_room_detail_t rm;
        online_join_mismatch_t mm;
        if (online_client_join_room(&ui->client, room_id, false, probe_sha, &rm, &mm)) {
            ui->active_room = rm;
            ui->in_room = true;
            ui->tate_ui = room_detail_is_tate(&rm);
            if (ui->tate_ui) ui->sys_filter = ONLINE_SYS_TATE;
            const online_rom_entry_t *m = online_rom_index_find_sha(&ui->roms, rm.rom_sha256);
            snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", m ? m->path : "");
            ui->base_rom_verified = (m != NULL);
            ui->rom_verified = (m != NULL);
            ui->screen = ONLINE_SCR_WAITING;
            return;
        }
        if (mm.is_mismatch && mm.expected_rom_sha256[0]) {
            const online_rom_entry_t *m = online_rom_index_find_sha(&ui->roms, mm.expected_rom_sha256);
            if (m && online_client_join_room(&ui->client, room_id, false, m->sha256, &rm, &mm)) {
                ui->active_room = rm;
                ui->in_room = true;
                ui->tate_ui = room_detail_is_tate(&rm);
                if (ui->tate_ui) ui->sys_filter = ONLINE_SYS_TATE;
                snprintf(ui->active_rom_path, sizeof ui->active_rom_path, "%s", m->path);
                ui->base_rom_verified = true;
                ui->rom_verified = true;
                ui->screen = ONLINE_SCR_WAITING;
                return;
            }
            char msg[64];
            snprintf(msg, sizeof msg, "NO MATCHING ROM FOR %.24s",
                     mm.title[0] ? mm.title : (fallback_title ? fallback_title : "ROOM"));
            online_ui_set_toast(ui, msg, true, 200);
            return;
        }
        online_ui_set_toast(ui, ui->client.last_error_msg[0] ? ui->client.last_error_msg
                                                             : "ROOM CLOSED OR FULL", true, 180);
        return;
    }

    char msg[64];
    snprintf(msg, sizeof msg, "ROOM %.28s SELECTED", fallback_title ? fallback_title : room_id);
    online_ui_set_toast(ui, msg, false, 180);
}

static void handle_quickchat_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        ui->popup = ONLINE_POPUP_NONE;
        return;
    }
    int total = ui->in_room ? 9 : 8;
    if (ui->tate_ui) {
        if (keys & OK_UP) ui->quickchat_sel = (ui->quickchat_sel + total - 1) % total;
        else if (keys & OK_DOWN) ui->quickchat_sel = (ui->quickchat_sel + 1) % total;
    } else {
        if (ui->in_room && ui->quickchat_sel == 0) {
            if (keys & OK_DOWN) ui->quickchat_sel = 1;
            else if (keys & OK_UP) ui->quickchat_sel = total - 1;
        } else {
            int base = ui->in_room ? 1 : 0;
            int idx = ui->quickchat_sel - base;
            int row = idx >> 1, col = idx & 1;
            if (keys & (OK_LEFT | OK_RIGHT)) col ^= 1;
            else if (keys & OK_UP) {
                if (row == 0 && ui->in_room) { ui->quickchat_sel = 0; row = -1; }
                else row = (row + 3) % 4;
            } else if (keys & OK_DOWN) {
                if (row == 3 && ui->in_room) { ui->quickchat_sel = 0; row = -1; }
                else row = (row + 1) % 4;
            }
            if (row >= 0) ui->quickchat_sel = base + row * 2 + col;
        }
    }
    if (keys & OK_A) {
        if (ui->in_room && ui->quickchat_sel == 0) {
            online_ui_send_chat_line(ui, "/invite", allow_network);
        } else {
            int idx = ui->quickchat_sel - (ui->in_room ? 1 : 0);
            if (idx >= 0 && idx < 8)
                online_ui_send_chat_line(ui, QUICKCHAT_ITEMS[idx], allow_network);
        }
        ui->popup = ONLINE_POPUP_NONE;
    }
}

static void handle_osk_popup(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        ui->popup = ONLINE_POPUP_NONE;
        return;
    }
    if (keys & OK_MINUS) {
        chat_input_backspace(ui);
        return;
    }
    if (keys & OK_ONE) {
        ui->osk_shift = !ui->osk_shift;
        return;
    }
    if (keys & OK_PLUS) {
        chat_submit_current(ui, allow_network);
        ui->popup = ONLINE_POPUP_NONE;
        return;
    }
    if (keys & OK_UP) ui->osk_r = (ui->osk_r + 4) % 5;
    if (keys & OK_DOWN) ui->osk_r = (ui->osk_r + 1) % 5;
    if (keys & OK_LEFT) {
        if (ui->osk_r == 4) {
            if (ui->osk_c < 2) ui->osk_c = 8;
            else if (ui->osk_c < 6) ui->osk_c = 0;
            else if (ui->osk_c < 8) ui->osk_c = 2;
            else ui->osk_c = 6;
        } else {
            ui->osk_c = (ui->osk_c + 9) % 10;
        }
    }
    if (keys & OK_RIGHT) {
        if (ui->osk_r == 4) {
            if (ui->osk_c < 2) ui->osk_c = 2;
            else if (ui->osk_c < 6) ui->osk_c = 6;
            else if (ui->osk_c < 8) ui->osk_c = 8;
            else ui->osk_c = 0;
        } else {
            ui->osk_c = (ui->osk_c + 1) % 10;
        }
    }
    if (keys & OK_A) {
        if (ui->osk_r < 4) {
            const char *k = ui->osk_shift ? OSK_UPPER[ui->osk_r][ui->osk_c]
                                          : OSK_LOWER[ui->osk_r][ui->osk_c];
            chat_input_insert_char(ui, k[0]);
        } else {
            if (ui->osk_c < 2) {
                ui->osk_shift = !ui->osk_shift;
            } else if (ui->osk_c < 6) {
                chat_input_insert_char(ui, ' ');
            } else if (ui->osk_c < 8) {
                chat_input_backspace(ui);
            } else {
                chat_submit_current(ui, allow_network);
                ui->popup = ONLINE_POPUP_NONE;
            }
        }
    }
}

static void handle_chat_tab(online_ui_t *ui, int keys, bool allow_network)
{
    const lounge_ring_t *ring = active_chat_ring(ui);
    int vis_idx[ONLINE_LOUNGE_MAX_MSGS];
    int vis_cnt = collect_visible_lounge_msgs(ui, ring, vis_idx);
    int max_lines = ui->tate_ui ? 18 : 12;

    if (keys & OK_B) {
        if (ui->chat_focus_history) {
            ui->chat_focus_history = false;
            ui->chat_scroll = 0;
        } else if (ui->in_room) {
            ui->screen = ONLINE_SCR_WAITING;
        } else {
            ui->exit_requested = true;
        }
        return;
    }

    /* Quick-Chat Wheel modal (X / 1) */
    if (keys & OK_ONE) {
        ui->quickchat_sel = 0;
        ui->popup = ONLINE_POPUP_QUICKCHAT;
        return;
    }

    /* Channel toggle (#lobby <-> #room) on 2 */
    if (keys & OK_TWO) {
        if (ui->in_room) {
            ui->chat_on_room = !ui->chat_on_room;
            ui->chat_focus_history = false;
            ui->chat_scroll = 0;
            if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        } else {
            online_ui_set_toast(ui, "JOIN/HOST ROOM FOR #ROOM CHAT", false, 150);
        }
        return;
    }

    if (keys & OK_UP) {
        if (vis_cnt > 0) {
            if (!ui->chat_focus_history) {
                ui->chat_focus_history = true;
                ui->chat_sel = vis_cnt - 1;
                ui->chat_scroll = 0;
            } else if (ui->chat_sel > 0) {
                ui->chat_sel--;
            }
            chat_wrap_row_t rows[CHAT_WRAP_MAX_ROWS];
            int first_row[ONLINE_LOUNGE_MAX_MSGS], last_row[ONLINE_LOUNGE_MAX_MSGS];
            int total_rows = build_chat_wrap_rows(ui, ring, vis_idx, vis_cnt, ui->tate_ui,
                                                  rows, first_row, last_row);
            int max_scroll = total_rows > max_lines ? (total_rows - max_lines) : 0;
            if (ui->chat_scroll > max_scroll) ui->chat_scroll = max_scroll;
            int end_row = total_rows - ui->chat_scroll;
            int start_row = end_row > max_lines ? (end_row - max_lines) : 0;
            if (first_row[ui->chat_sel] < start_row) {
                ui->chat_scroll = total_rows - (first_row[ui->chat_sel] + max_lines);
                if (ui->chat_scroll < 0) ui->chat_scroll = 0;
                if (ui->chat_scroll > max_scroll) ui->chat_scroll = max_scroll;
            }
        }
        return;
    }

    if (keys & OK_DOWN) {
        if (ui->chat_focus_history) {
            if (ui->chat_sel + 1 < vis_cnt) {
                ui->chat_sel++;
                chat_wrap_row_t rows[CHAT_WRAP_MAX_ROWS];
                int first_row[ONLINE_LOUNGE_MAX_MSGS], last_row[ONLINE_LOUNGE_MAX_MSGS];
                int total_rows = build_chat_wrap_rows(ui, ring, vis_idx, vis_cnt, ui->tate_ui,
                                                      rows, first_row, last_row);
                int max_scroll = total_rows > max_lines ? (total_rows - max_lines) : 0;
                if (ui->chat_scroll > max_scroll) ui->chat_scroll = max_scroll;
                int end_row = total_rows - ui->chat_scroll;
                if (last_row[ui->chat_sel] >= end_row) {
                    ui->chat_scroll = total_rows - (last_row[ui->chat_sel] + 1);
                    if (ui->chat_scroll < 0) ui->chat_scroll = 0;
                    if (ui->chat_scroll > max_scroll) ui->chat_scroll = max_scroll;
                }
            } else {
                ui->chat_focus_history = false;
                ui->chat_scroll = 0;
            }
        }
        return;
    }

    if (keys & OK_PLUS) {
        if (ui->chat_input[0]) {
            chat_submit_current(ui, allow_network);
        } else {
            ui->osk_r = 1; ui->osk_c = 0;
            ui->popup = ONLINE_POPUP_OSK;
        }
        return;
    }

    if (keys & OK_A) {
        if (ui->chat_focus_history && vis_cnt > 0) {
            int sel = ui->chat_sel;
            if (sel < 0) sel = 0;
            if (sel >= vis_cnt) sel = vis_cnt - 1;
            const lounge_msg_t *m = &ring->msgs[vis_idx[sel]];
            if ((m->kind == LOUNGE_MSG_ROOM || m->kind == LOUNGE_MSG_INVITE) && m->room_id[0]) {
                jump_to_room_id(ui, m->room_id, m->title[0] ? m->title : m->text, allow_network);
                return;
            }
            /* Pressing A on a non-room history line returns to input bar */
            ui->chat_focus_history = false;
            return;
        }
        /* Open 240p On-Screen Keyboard on input bar */
        ui->osk_r = 1;
        ui->osk_c = 0;
        ui->popup = ONLINE_POPUP_OSK;
    }
}

static void handle_online_tab(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        if (ui->in_room) {
            ui->screen = ONLINE_SCR_WAITING;
        } else {
            ui->exit_requested = true;
        }
        return;
    }
    if (keys & OK_ONE) {
        ui->tab = ONLINE_TAB_FRIENDS;
        ui->social_sel = ui->social_top = 0;
        return;
    }
    if (keys & OK_MINUS) {
        online_ui_begin_tag_edit(ui);
        ui->tab = ONLINE_TAB_PROFILE;
        ui->screen = ONLINE_SCR_TAG_SETUP;
        return;
    }
    int total = ui->online_player_count;
    if ((keys & OK_UP) && total > 0) {
        ui->online_sel = (ui->online_sel + total - 1) % total;
    } else if ((keys & OK_DOWN) && total > 0) {
        ui->online_sel = (ui->online_sel + 1) % total;
    } else if ((keys & OK_A) && total > 0) {
        const lounge_player_t *pl = &ui->online_players[ui->online_sel];
        if (!strcasecmp(pl->status, "hosting") && pl->room_id[0]) {
            jump_to_room_id(ui, pl->room_id, pl->game, allow_network);
        } else if (pl->nick[0]) {
            ui->tab = ONLINE_TAB_CHAT;
            ui->chat_on_room = false;
            ui->chat_focus_history = false;
            ui->chat_unread = 0;
            snprintf(ui->chat_input, sizeof ui->chat_input, "@%s ", pl->nick);
            ui->chat_cursor = (int)strlen(ui->chat_input);
            char msg[64];
            snprintf(msg, sizeof msg, "PINGING @%.20s IN #LOBBY", pl->nick);
            online_ui_set_toast(ui, msg, false, 150);
        }
    }
    if (ui->online_sel < ui->online_top) ui->online_top = ui->online_sel;
    int vis = ui->tate_ui ? 5 : 4;
    if (ui->online_sel >= ui->online_top + vis) ui->online_top = ui->online_sel - (vis - 1);
}

static void handle_tag_setup_input(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_ROOMS;
        return;
    }
    if (keys & OK_TABL) {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_ONLINE;
        return;
    }
    if (keys & OK_TABR) {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_ROOMS;
        return;
    }
    if (keys & OK_MINUS) {
        size_t n = strlen(ui->edit_tag);
        if (n > 0) ui->edit_tag[n - 1] = 0;
        return;
    }
    if (keys & OK_PLUS) {
        save_tag_changes(ui, allow_network);
        return;
    }

    if (ui->tag_focus == ONLINE_TAG_FOCUS_GRID) {
        if (keys & OK_UP) ui->grid_r = (ui->grid_r + 4) % 5;
        else if (keys & OK_DOWN) ui->grid_r = (ui->grid_r + 1) % 5;
        else if (keys & OK_LEFT) ui->grid_c = (ui->grid_c + 7) % 8;
        else if (keys & OK_RIGHT) {
            if (ui->grid_c == 7) {
                ui->tag_focus = (ui->grid_r >= 3) ? ONLINE_TAG_FOCUS_REGION : ONLINE_TAG_FOCUS_COLOR;
            } else {
                ui->grid_c++;
            }
        } else if (keys & OK_A) {
            const char *k = TAG_GRID[ui->grid_r][ui->grid_c];
            if (!strcmp(k, "DEL")) {
                size_t n = strlen(ui->edit_tag);
                if (n > 0) ui->edit_tag[n - 1] = 0;
            } else if (!strcmp(k, "OK")) {
                save_tag_changes(ui, allow_network);
            } else {
                size_t n = strlen(ui->edit_tag);
                if (n < ONLINE_TAG_MAX) {
                    ui->edit_tag[n] = k[0];
                    ui->edit_tag[n + 1] = 0;
                }
            }
        }
    } else if (ui->tag_focus == ONLINE_TAG_FOCUS_COLOR) {
        if (keys & OK_LEFT) {
            if (ui->edit_color == 0) ui->tag_focus = ONLINE_TAG_FOCUS_GRID;
            else ui->edit_color--;
        } else if (keys & OK_RIGHT) {
            ui->edit_color = (ui->edit_color + 1) % ONLINE_COLOR_COUNT;
        } else if (keys & OK_DOWN) {
            ui->tag_focus = ONLINE_TAG_FOCUS_ICON;
        } else if (keys & OK_UP) {
            ui->tag_focus = ONLINE_TAG_FOCUS_REGION;
        }
    } else if (ui->tag_focus == ONLINE_TAG_FOCUS_ICON) {
        if (keys & OK_LEFT) ui->edit_icon = (ui->edit_icon + ONLINE_ICON_COUNT - 1) % ONLINE_ICON_COUNT;
        else if (keys & OK_RIGHT) ui->edit_icon = (ui->edit_icon + 1) % ONLINE_ICON_COUNT;
        else if (keys & OK_UP) ui->tag_focus = ONLINE_TAG_FOCUS_COLOR;
        else if (keys & OK_DOWN) ui->tag_focus = ONLINE_TAG_FOCUS_REGION;
    } else if (ui->tag_focus == ONLINE_TAG_FOCUS_REGION) {
        if (keys & OK_LEFT) ui->edit_region = (ui->edit_region + ONLINE_REGION_COUNT - 1) % ONLINE_REGION_COUNT;
        else if (keys & OK_RIGHT) ui->edit_region = (ui->edit_region + 1) % ONLINE_REGION_COUNT;
        else if (keys & OK_UP) ui->tag_focus = ONLINE_TAG_FOCUS_ICON;
        else if (keys & OK_DOWN) ui->tag_focus = ONLINE_TAG_FOCUS_GRID;
    }
}

static void handle_waiting_input(online_ui_t *ui, int keys, bool allow_network)
{
    if (keys & OK_B) {
        if (allow_network && ui->authenticated && ui->active_room.id[0])
            online_client_leave(&ui->client, ui->active_room.id);
        ui->in_room = false;
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tate_ui = online_ui_is_rot90(ui);
        if (allow_network) online_ui_refresh_rooms(ui);
        return;
    }
    if (keys & OK_A) {
        if (!allow_network || !ui->authenticated) return;
        bool cur_ready = false;
        for (int i = 0; i < ui->active_room.player_count; i++) {
            if (!strcmp(ui->active_room.players[i].player_id, ui->profile.player_id))
                cur_ready = ui->active_room.players[i].ready;
        }
        online_room_detail_t updated;
        if (online_client_set_ready(&ui->client, ui->active_room.id, !cur_ready, &updated)) {
            ui->active_room = updated;
            if (ui->active_room.has_launch) prepare_launch_handoff(ui);
        } else {
            online_ui_set_toast(ui, ui->client.last_error_msg, true, 180);
        }
        return;
    }
    if (keys & OK_ONE) {
        /* Jump directly into #room chat while in waiting room */
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_CHAT;
        ui->chat_on_room = true;
        ui->chat_focus_history = false;
        ui->chat_unread = 0;
        if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        return;
    }
    if (keys & OK_TWO) {
        if (!allow_network || !ui->authenticated) return;
        online_room_detail_t updated;
        if (online_client_kick(&ui->client, ui->active_room.id, 1, &updated)) {
            ui->active_room = updated;
            online_ui_set_toast(ui, "PLAYER 2 KICKED", false, 150);
        }
    }
}

void online_ui_handle_input(online_ui_t *ui, int keys, bool allow_network)
{
    ui->frame++;
    if (ui->toast_timer > 0) ui->toast_timer--;
    if (ui->chat_typing_cooldown > 0) ui->chat_typing_cooldown--;

    if (ui->popup == ONLINE_POPUP_CODE) { handle_code_popup(ui, keys, allow_network); return; }
    if (ui->popup == ONLINE_POPUP_HOST) { handle_host_popup(ui, keys, allow_network); return; }
    if (ui->popup == ONLINE_POPUP_ADD_FRIEND) { handle_add_friend_popup(ui, keys, allow_network); return; }
    if (ui->popup == ONLINE_POPUP_PATCH_PICKER) { handle_patch_picker_popup(ui, keys); return; }
    if (ui->popup == ONLINE_POPUP_HOST_PATCH) { handle_host_patch_popup(ui, keys, allow_network); return; }
    if (ui->popup == ONLINE_POPUP_QUICKCHAT) { handle_quickchat_popup(ui, keys, allow_network); return; }
    if (ui->popup == ONLINE_POPUP_OSK) { handle_osk_popup(ui, keys, allow_network); return; }

    if (ui->screen == ONLINE_SCR_PAUSE) {
        if (keys & OK_B) { ui->screen = ONLINE_SCR_LOBBIES; return; }
        if (keys & OK_UP) ui->pause.sel = (ui->pause.sel + 3) % 4;
        else if (keys & OK_DOWN) ui->pause.sel = (ui->pause.sel + 1) % 4;
        return;
    }

    if (ui->screen == ONLINE_SCR_WAITING) {
        handle_waiting_input(ui, keys, allow_network);
        return;
    }

    if (ui->screen == ONLINE_SCR_TAG_SETUP || ui->tab == ONLINE_TAB_PROFILE) {
        handle_tag_setup_input(ui, keys, allow_network);
        return;
    }

    /* 3-tab Scanline Lounge switching with L/R: ROOMS (0) <-> CHAT (1) <-> ONLINE (2) */
    if (keys & OK_TABR) {
        int cur = (ui->tab == ONLINE_TAB_FRIENDS) ? ONLINE_TAB_ONLINE : (int)ui->tab;
        ui->tab = (online_tab_t)((cur + 1) % 3);
        if (ui->tab == ONLINE_TAB_CHAT) {
            ui->chat_unread = 0;
            ui->chat_focus_history = false;
            if (ui->in_room) ui->chat_on_room = true;
            if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        } else if (ui->tab == ONLINE_TAB_ONLINE) {
            if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        }
        return;
    }
    if (keys & OK_TABL) {
        int cur = (ui->tab == ONLINE_TAB_FRIENDS) ? ONLINE_TAB_ONLINE : (int)ui->tab;
        ui->tab = (online_tab_t)((cur + 2) % 3);
        if (ui->tab == ONLINE_TAB_CHAT) {
            ui->chat_unread = 0;
            ui->chat_focus_history = false;
            if (ui->in_room) ui->chat_on_room = true;
            if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        } else if (ui->tab == ONLINE_TAB_ONLINE) {
            if (allow_network && ui->connected) online_ui_poll_lounge(ui);
        }
        return;
    }

    if (ui->tab == ONLINE_TAB_CHAT) {
        handle_chat_tab(ui, keys, allow_network);
        return;
    }

    if (ui->tab == ONLINE_TAB_ONLINE) {
        handle_online_tab(ui, keys, allow_network);
        return;
    }

    if (keys & OK_B) {
        if (ui->tab == ONLINE_TAB_FRIENDS) {
            ui->tab = ONLINE_TAB_ONLINE;
            return;
        }
        if (ui->in_room) {
            ui->screen = ONLINE_SCR_WAITING;
            return;
        }
        ui->exit_requested = true;
        return;
    }

    if (ui->tab == ONLINE_TAB_FRIENDS) {
        int total = ui->show_blocks ? ui->social.block_count : ui->social.friend_count;
        if ((keys & OK_UP) && total > 0) {
            ui->social_sel = (ui->social_sel + total - 1) % total;
        } else if ((keys & OK_DOWN) && total > 0) {
            ui->social_sel = (ui->social_sel + 1) % total;
        } else if (keys & OK_ONE) {
            ui->show_blocks = !ui->show_blocks;
            ui->social_sel = ui->social_top = 0;
        } else if (keys & OK_PLUS) {
            ui->friend_buf[0] = 0;
            ui->friend_r = ui->friend_c = 0;
            ui->popup = ONLINE_POPUP_ADD_FRIEND;
        } else if ((keys & OK_A) && total > 0) {
            if (ui->show_blocks) {
                if (allow_network && ui->authenticated) {
                    online_client_remove_block(&ui->client, ui->social.blocks[ui->social_sel].player_id);
                    online_ui_refresh_friends(ui);
                }
            } else if (ui->social.friends[ui->social_sel].room_code[0]) {
                attempt_join_by_code(ui, ui->social.friends[ui->social_sel].room_code, allow_network);
            }
        }
        if (ui->social_sel < ui->social_top) ui->social_top = ui->social_sel;
        int soc_vis = ui->tate_ui ? 5 : 4;
        if (ui->social_sel >= ui->social_top + soc_vis) ui->social_top = ui->social_sel - (soc_vis - 1);
        return;
    }

    /* LOBBIES tab */
    online_ui_reconcile_filters(ui);
    int vis_idx[ONLINE_MAX_ROOMS];
    int vis_count = build_visible_rooms(ui, vis_idx);
    bool on_tate_tab = (ui->sys_filter == ONLINE_SYS_TATE);
    int vis_rows = on_tate_tab ? 5 : 4;

    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);

    /* Unified dynamic system tab cycling:
     * - 2/ZL/ZR always cycles unified tabs (ALL + live NES/SNES/GEN/ARC/TATE)
     * - On TATE tab, LEFT/RIGHT also cycles unified tabs (returning immediately to horizontal)
     * - Switching onto TATE immediately rotates 90 deg (rot90=true); switching off returns to horizontal */
    int sys_cycle_mask = on_tate_tab ? (OK_TWO | OK_ZL | OK_ZR | OK_LEFT | OK_RIGHT)
                                     : (OK_TWO | OK_ZL | OK_ZR);
    if (keys & sys_cycle_mask) {
        if (npills > 1) {
            int cur = 0;
            for (int i = 0; i < npills; i++) {
                if (pills[i] == (int)ui->sys_filter) { cur = i; break; }
            }
            int dir = (keys & (OK_ZL | OK_LEFT)) ? (npills - 1) : 1;
            ui->sys_filter = (online_sys_filter_t)pills[(cur + dir) % npills];
        } else {
            ui->sys_filter = ONLINE_SYS_ALL;
        }
        if (ui->sys_filter != ONLINE_SYS_TATE) ui->entered_from_tate = false;
        ui->tate_ui = online_ui_is_rot90(ui);
        ui->room_sel = ui->room_top = 0;
        if (allow_network && ui->authenticated) online_ui_refresh_rooms(ui);
        return;
    }

    if (!on_tate_tab && (keys & (OK_LEFT | OK_RIGHT))) {
        int d = (keys & OK_RIGHT) ? 1 : 2;
        ui->mod_filter = (online_mod_filter_t)(((int)ui->mod_filter + d) % 3);
        ui->room_sel = ui->room_top = 0;
        if (allow_network && ui->authenticated) online_ui_refresh_rooms(ui);
        return;
    }

    if ((keys & OK_UP) && vis_count > 0) {
        ui->room_sel = (ui->room_sel + vis_count - 1) % vis_count;
    } else if ((keys & OK_DOWN) && vis_count > 0) {
        ui->room_sel = (ui->room_sel + 1) % vis_count;
    } else if (keys & OK_PLUS) {
        ui->host_rom_locked = false;
        ui->host_patch_locked = false;
        int pick = find_first_rom_for_sys_filter(ui);
        if (pick >= 0) {
            enum core prev_c = (ui->host_rom_idx >= 0 && ui->host_rom_idx < ui->roms.count)
                               ? ui->roms.items[ui->host_rom_idx].core : NES;
            ui->host_rom_idx = pick;
            if (ui->roms.items[pick].core != prev_c) ui->host_patch_idx = -1;
        }
        ui->popup = ONLINE_POPUP_HOST;
        ui->host_row = 0;
    } else if (keys & OK_ONE) {
        ui->code_buf[0] = 0;
        ui->code_r = ui->code_c = 0;
        ui->popup = ONLINE_POPUP_CODE;
    } else if ((keys & OK_A) && vis_count > 0) {
        int sel = ui->room_sel < vis_count ? ui->room_sel : 0;
        attempt_join_room_summary(ui, &ui->rooms[vis_idx[sel]], allow_network);
    }
    if (ui->room_sel < ui->room_top) ui->room_top = ui->room_sel;
    if (ui->room_sel >= ui->room_top + vis_rows) ui->room_top = ui->room_sel - (vis_rows - 1);
}

void online_ui_load_demo_state(online_ui_t *ui)
{
    strcpy(ui->profile.player_id, "1111222233334444");
    strcpy(ui->profile.tag, "JOEL");
    strcpy(ui->profile.discriminator, "4821");
    online_profile_rebuild_handle(&ui->profile);
    ui->profile.color = ONLINE_COLOR_GOLD;
    ui->profile.icon = ONLINE_ICON_CRT;
    ui->profile.region = ONLINE_REGION_USE;
    ui->authenticated = true;
    ui->connected = true;
    ui->server_ping_ms = 18;
    online_ui_begin_tag_edit(ui);

    /* Demo ROMs matching Contra & SMB3 */
    static const char *sha_contra = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    static const char *sha_smb3   = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    static const char *sha_tmnt   = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    static const char *sha_dd2    = "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd";

    online_rom_index_free(&ui->roms);
    ui->roms.items = calloc(2, sizeof(online_rom_entry_t));
    if (ui->roms.items) {
        ui->roms.cap = 2;
        ui->roms.count = 2;
        ui->roms.items[0].core = NES;
        strcpy(ui->roms.items[0].path, "sd:/fceugx/roms/NES/Contra (USA).nes");
        strcpy(ui->roms.items[0].title, "CONTRA (USA)");
        strcpy(ui->roms.items[0].sha256, sha_contra);
        ui->roms.items[1].core = NES;
        strcpy(ui->roms.items[1].path, "sd:/fceugx/roms/NES/Super Mario Bros 3 (USA).nes");
        strcpy(ui->roms.items[1].title, "SUPER MARIO BROS 3");
        strcpy(ui->roms.items[1].sha256, sha_smb3);
    }

    ui->room_count = 4;
    ui->room_sel = 0;
    ui->room_top = 0;
    ui->sys_filter = ONLINE_SYS_ALL;
    ui->mod_filter = ONLINE_FILTER_ALL;

    memset(ui->rooms, 0, sizeof ui->rooms);
    strcpy(ui->rooms[0].id, "room01"); strcpy(ui->rooms[0].code, "K7M2");
    strcpy(ui->rooms[0].visibility, "public"); strcpy(ui->rooms[0].system, "nes");
    strcpy(ui->rooms[0].engine, "fceugx"); strcpy(ui->rooms[0].title, "CONTRA");
    strcpy(ui->rooms[0].rom_sha256, sha_contra); strcpy(ui->rooms[0].region, "US-E");
    strcpy(ui->rooms[0].mode, "rollback"); ui->rooms[0].delay = 2;
    ui->rooms[0].players = 1; ui->rooms[0].max_players = 2;
    strcpy(ui->rooms[0].host_tag, "CRT_KID"); ui->rooms[0].ping_ms = 24;

    strcpy(ui->rooms[1].id, "room02"); strcpy(ui->rooms[1].code, "P4W9");
    strcpy(ui->rooms[1].visibility, "public"); strcpy(ui->rooms[1].system, "nes");
    strcpy(ui->rooms[1].engine, "fceugx"); strcpy(ui->rooms[1].title, "SUPER MARIO BROS 3");
    strcpy(ui->rooms[1].rom_sha256, sha_smb3); strcpy(ui->rooms[1].region, "US-E");
    strcpy(ui->rooms[1].mode, "rollback"); ui->rooms[1].delay = 2;
    ui->rooms[1].players = 1; ui->rooms[1].max_players = 2;
    strcpy(ui->rooms[1].host_tag, "RETRO84"); ui->rooms[1].ping_ms = 38;

    strcpy(ui->rooms[2].id, "room03"); strcpy(ui->rooms[2].code, "N8X3");
    strcpy(ui->rooms[2].visibility, "public"); strcpy(ui->rooms[2].system, "nes");
    strcpy(ui->rooms[2].engine, "fceugx"); strcpy(ui->rooms[2].title, "TMNT II");
    strcpy(ui->rooms[2].rom_sha256, sha_tmnt); strcpy(ui->rooms[2].region, "US-E");
    strcpy(ui->rooms[2].mode, "lockstep"); ui->rooms[2].delay = 3;
    ui->rooms[2].players = 1; ui->rooms[2].max_players = 2;
    strcpy(ui->rooms[2].host_tag, "PIXEL99"); ui->rooms[2].ping_ms = 52;

    strcpy(ui->rooms[3].id, "room04"); strcpy(ui->rooms[3].code, "B2R6");
    strcpy(ui->rooms[3].visibility, "public"); strcpy(ui->rooms[3].system, "nes");
    strcpy(ui->rooms[3].engine, "fceugx"); strcpy(ui->rooms[3].title, "DOUBLE DRAGON II");
    strcpy(ui->rooms[3].rom_sha256, sha_dd2); strcpy(ui->rooms[3].region, "US-E");
    strcpy(ui->rooms[3].mode, "rollback"); ui->rooms[3].delay = 2;
    ui->rooms[3].players = 2; ui->rooms[3].max_players = 2;
    strcpy(ui->rooms[3].host_tag, "PVM_DAN"); ui->rooms[3].ping_ms = 19;

    /* Demo Waiting Room state */
    memset(&ui->active_room, 0, sizeof ui->active_room);
    strcpy(ui->active_room.id, "room01");
    strcpy(ui->active_room.code, "K7M2");
    strcpy(ui->active_room.visibility, "public");
    strcpy(ui->active_room.system, "nes");
    strcpy(ui->active_room.engine, "fceugx");
    strcpy(ui->active_room.title, "CONTRA");
    strcpy(ui->active_room.rom_sha256, sha_contra);
    strcpy(ui->active_room.region, "US-E");
    strcpy(ui->active_room.video_timing, "ntsc");
    strcpy(ui->active_room.mode, "rollback");
    ui->active_room.delay = 2;
    ui->active_room.max_players = 2;
    ui->active_room.player_count = 2;

    ui->active_room.players[0].slot = 0;
    strcpy(ui->active_room.players[0].seat, "P1");
    strcpy(ui->active_room.players[0].player_id, "1111222233334444");
    strcpy(ui->active_room.players[0].handle, "JOEL#4821");
    strcpy(ui->active_room.players[0].tag, "JOEL");
    strcpy(ui->active_room.players[0].discriminator, "4821");
    ui->active_room.players[0].color = ONLINE_COLOR_GOLD;
    ui->active_room.players[0].icon = ONLINE_ICON_CRT;
    ui->active_room.players[0].region = ONLINE_REGION_USE;
    ui->active_room.players[0].ready = true;
    ui->active_room.players[0].is_host = true;

    ui->active_room.players[1].slot = 1;
    strcpy(ui->active_room.players[1].seat, "P2");
    strcpy(ui->active_room.players[1].player_id, "5555666677778888");
    strcpy(ui->active_room.players[1].handle, "CRT_KID#1092");
    strcpy(ui->active_room.players[1].tag, "CRT_KID");
    strcpy(ui->active_room.players[1].discriminator, "1092");
    ui->active_room.players[1].color = ONLINE_COLOR_CYAN;
    ui->active_room.players[1].icon = ONLINE_ICON_PAD;
    ui->active_room.players[1].region = ONLINE_REGION_USE;
    ui->active_room.players[1].ready = true;
    ui->active_room.players[1].is_host = false;

    strcpy(ui->active_rom_path, "SD:/FCEUGX/ROMS/NES");
    ui->base_rom_verified = true;
    ui->rom_verified = true;
}

void online_ui_load_demo_mod_state(online_ui_t *ui, const char *which)
{
    online_ui_load_demo_state(ui);

    /* Synthetic test-only mod rooms (zero prewired or bundled third-party hacks). */
    static const char *sha_base_a = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    static const char *sha_base_b = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    static const char *sha_mod_a  = "1111111111111111111111111111111111111111111111111111111111111111";
    static const char *sha_mod_b  = "2222222222222222222222222222222222222222222222222222222222222222";
    static const char *sha_pat_a  = "0221ae6f4a09c8d17b54e291f30684c1a9d2e7b45c63f8019a4e7d2c1b30f5a8";
    static const char *sha_pat_b  = "4f32e597fbb49012c6a38d41e7b02c5f9814d6a3e2c7091b54f8a2d6c3e10794";

    /* Room 0: Modded room where guest owns clean base ROM -> GET MOD badge */
    strcpy(ui->rooms[0].id, "mod01"); strcpy(ui->rooms[0].code, "M7Q4");
    strcpy(ui->rooms[0].title, "CO-OP DEMO MOD");
    strcpy(ui->rooms[0].rom_sha256, sha_mod_a);
    strcpy(ui->rooms[0].base_rom_sha256, sha_base_a);
    ui->rooms[0].is_modded = true;
    ui->rooms[0].patch.present = true;
    strcpy(ui->rooms[0].patch.name, "USER_COOP_TEST.IPS");
    strcpy(ui->rooms[0].patch.format, "ips");
    ui->rooms[0].patch.size = 18432;
    strcpy(ui->rooms[0].patch.sha256, sha_pat_a);
    ui->rooms[0].patch.available = true;
    strcpy(ui->rooms[0].host_tag, "CRT_KID");
    ui->rooms[0].ping_ms = 22;

    /* Room 1: Classic stock room */
    ui->rooms[1].is_modded = false;
    ui->rooms[1].patch.present = false;
    strcpy(ui->rooms[1].base_rom_sha256, sha_base_b);

    /* Room 2: Modded BPS room */
    strcpy(ui->rooms[2].id, "mod02"); strcpy(ui->rooms[2].code, "B9K5");
    strcpy(ui->rooms[2].title, "PALETTE FIX");
    strcpy(ui->rooms[2].rom_sha256, sha_mod_b);
    strcpy(ui->rooms[2].base_rom_sha256, sha_base_b);
    ui->rooms[2].is_modded = true;
    ui->rooms[2].patch.present = true;
    strcpy(ui->rooms[2].patch.name, "USER_PALETTE.BPS");
    strcpy(ui->rooms[2].patch.format, "bps");
    ui->rooms[2].patch.size = 6144;
    strcpy(ui->rooms[2].patch.sha256, sha_pat_b);
    ui->rooms[2].patch.available = true;
    strcpy(ui->rooms[2].host_tag, "PIXEL99");
    ui->rooms[2].ping_ms = 34;

    if (which && !strcmp(which, "mod-lobbies")) {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
        ui->mod_filter = ONLINE_FILTER_ALL;
        ui->room_sel = 0;
        ui->room_top = 0;
    } else if (which && !strcmp(which, "patch-picker")) {
        /* Uses REAL patches scanned from sd:/patches/nes/ if any exist on SD! */
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_PATCH_PICKER;
        ui->patch_picker_sel = ui->patches.count > 0 ? 1 : 0;
        ui->patch_picker_top = 0;
    } else if (which && !strcmp(which, "host-patch")) {
        ui->screen = ONLINE_SCR_WAITING;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->active_room.is_modded = true;
        strcpy(ui->active_room.code, "M7Q4");
        strcpy(ui->active_room.title, "CO-OP DEMO MOD");
        strcpy(ui->active_room.rom_sha256, sha_mod_a);
        strcpy(ui->active_room.base_rom_sha256, sha_base_a);
        ui->active_room.patch.present = true;
        strcpy(ui->active_room.patch.name, "USER_COOP_TEST.IPS");
        strcpy(ui->active_room.patch.format, "ips");
        ui->active_room.patch.size = 18432;
        strcpy(ui->active_room.patch.sha256, sha_pat_a);
        ui->active_room.patch.available = true;
        ui->active_room.players[1].ready = false;
        ui->active_room.players[1].patch_synced = false;
        ui->base_rom_verified = true;
        ui->rom_verified = false;
        ui->host_patch_save_to_sd = false;
        ui->popup = ONLINE_POPUP_HOST_PATCH;
    }
}

void online_ui_load_demo_snes_state(online_ui_t *ui, const char *which)
{
    online_ui_load_demo_state(ui);

    static const char *sha_smw    = "3333333333333333333333333333333333333333333333333333333333333333";
    static const char *sha_c3     = "4444444444444444444444444444444444444444444444444444444444444444";
    static const char *sha_c3_mod = "5555555555555555555555555555555555555555555555555555555555555555";
    static const char *sha_pat    = "6666666666666666666666666666666666666666666666666666666666666666";
    static const char *sha_contra = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    static const char *sha_smb3   = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

    online_rom_index_free(&ui->roms);
    ui->roms.items = calloc(4, sizeof(online_rom_entry_t));
    if (ui->roms.items) {
        ui->roms.cap = 4;
        ui->roms.count = 4;
        ui->roms.items[0].core = SNES;
        strcpy(ui->roms.items[0].path, "sd:/snes9xgx/roms/Super Mario World (USA).sfc");
        strcpy(ui->roms.items[0].title, "SUPER MARIO WORLD");
        strcpy(ui->roms.items[0].sha256, sha_smw);
        ui->roms.items[1].core = SNES;
        strcpy(ui->roms.items[1].path, "sd:/snes9xgx/roms/Contra III (USA).smc");
        strcpy(ui->roms.items[1].title, "CONTRA III");
        strcpy(ui->roms.items[1].sha256, sha_c3);
        ui->roms.items[2].core = NES;
        strcpy(ui->roms.items[2].path, "sd:/fceugx/roms/NES/Contra (USA).nes");
        strcpy(ui->roms.items[2].title, "CONTRA");
        strcpy(ui->roms.items[2].sha256, sha_contra);
        ui->roms.items[3].core = NES;
        strcpy(ui->roms.items[3].path, "sd:/fceugx/roms/NES/Super Mario Bros 3 (USA).nes");
        strcpy(ui->roms.items[3].title, "SUPER MARIO BROS 3");
        strcpy(ui->roms.items[3].sha256, sha_smb3);
    }

    ui->room_count = 4;
    ui->room_sel = 0;
    ui->room_top = 0;
    ui->sys_filter = ONLINE_SYS_ALL;
    ui->mod_filter = ONLINE_FILTER_ALL;
    memset(ui->rooms, 0, sizeof ui->rooms);

    /* Row 0: Classic SNES room (MATCH) */
    strcpy(ui->rooms[0].id, "sn01"); strcpy(ui->rooms[0].code, "S7M4");
    strcpy(ui->rooms[0].visibility, "public"); strcpy(ui->rooms[0].system, "snes");
    strcpy(ui->rooms[0].engine, "snes9xgx"); ui->rooms[0].input_bytes = 2;
    strcpy(ui->rooms[0].title, "SUPER MARIO WORLD");
    strcpy(ui->rooms[0].rom_sha256, sha_smw); strcpy(ui->rooms[0].base_rom_sha256, sha_smw);
    strcpy(ui->rooms[0].region, "US-E"); strcpy(ui->rooms[0].mode, "lockstep");
    ui->rooms[0].delay = 2; ui->rooms[0].players = 1; ui->rooms[0].max_players = 2;
    strcpy(ui->rooms[0].host_tag, "CRT_KID"); ui->rooms[0].ping_ms = 21;

    /* Row 1: Modded SNES room (GET MOD) */
    strcpy(ui->rooms[1].id, "sn02"); strcpy(ui->rooms[1].code, "C3X9");
    strcpy(ui->rooms[1].visibility, "public"); strcpy(ui->rooms[1].system, "snes");
    strcpy(ui->rooms[1].engine, "snes9xgx"); ui->rooms[1].input_bytes = 2;
    strcpy(ui->rooms[1].title, "CONTRA III");
    strcpy(ui->rooms[1].rom_sha256, sha_c3_mod); strcpy(ui->rooms[1].base_rom_sha256, sha_c3);
    ui->rooms[1].is_modded = true; ui->rooms[1].patch.present = true;
    strcpy(ui->rooms[1].patch.name, "USER_COOP.BPS");
    strcpy(ui->rooms[1].patch.format, "bps");
    ui->rooms[1].patch.size = 12288;
    strcpy(ui->rooms[1].patch.sha256, sha_pat);
    ui->rooms[1].patch.available = true;
    strcpy(ui->rooms[1].region, "US-E"); strcpy(ui->rooms[1].mode, "lockstep");
    ui->rooms[1].delay = 2; ui->rooms[1].players = 1; ui->rooms[1].max_players = 2;
    strcpy(ui->rooms[1].host_tag, "PIXEL99"); ui->rooms[1].ping_ms = 34;

    /* Row 2: Classic NES room (MATCH) */
    strcpy(ui->rooms[2].id, "ne01"); strcpy(ui->rooms[2].code, "K7M2");
    strcpy(ui->rooms[2].visibility, "public"); strcpy(ui->rooms[2].system, "nes");
    strcpy(ui->rooms[2].engine, "fceugx"); ui->rooms[2].input_bytes = 1;
    strcpy(ui->rooms[2].title, "CONTRA");
    strcpy(ui->rooms[2].rom_sha256, sha_contra); strcpy(ui->rooms[2].base_rom_sha256, sha_contra);
    strcpy(ui->rooms[2].region, "US-E"); strcpy(ui->rooms[2].mode, "rollback");
    ui->rooms[2].delay = 2; ui->rooms[2].players = 1; ui->rooms[2].max_players = 2;
    strcpy(ui->rooms[2].host_tag, "RETRO84"); ui->rooms[2].ping_ms = 28;

    /* Row 3: Classic NES room (FULL) */
    strcpy(ui->rooms[3].id, "ne02"); strcpy(ui->rooms[3].code, "P4W9");
    strcpy(ui->rooms[3].visibility, "public"); strcpy(ui->rooms[3].system, "nes");
    strcpy(ui->rooms[3].engine, "fceugx"); ui->rooms[3].input_bytes = 1;
    strcpy(ui->rooms[3].title, "SUPER MARIO BROS 3");
    strcpy(ui->rooms[3].rom_sha256, sha_smb3); strcpy(ui->rooms[3].base_rom_sha256, sha_smb3);
    strcpy(ui->rooms[3].region, "US-E"); strcpy(ui->rooms[3].mode, "rollback");
    ui->rooms[3].delay = 2; ui->rooms[3].players = 2; ui->rooms[3].max_players = 2;
    strcpy(ui->rooms[3].host_tag, "PVM_DAN"); ui->rooms[3].ping_ms = 19;

    /* SNES Waiting Room */
    strcpy(ui->active_room.id, "sn01");
    strcpy(ui->active_room.code, "S7M4");
    strcpy(ui->active_room.system, "snes");
    strcpy(ui->active_room.engine, "snes9xgx");
    ui->active_room.input_bytes = 2;
    strcpy(ui->active_room.title, "SUPER MARIO WORLD");
    strcpy(ui->active_room.rom_sha256, sha_smw);
    strcpy(ui->active_room.base_rom_sha256, sha_smw);
    strcpy(ui->active_room.mode, "lockstep");
    ui->active_room.delay = 2;
    strcpy(ui->active_rom_path, "SD:/SNES9XGX/ROMS");

    if (which && !strcmp(which, "snes-waiting")) {
        ui->screen = ONLINE_SCR_WAITING;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    } else {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    }
}

void online_ui_load_demo_genesis_state(online_ui_t *ui, const char *which)
{
    online_ui_load_demo_state(ui);

    static const char *sha_sonic2  = "7777777777777777777777777777777777777777777777777777777777777777";
    static const char *sha_sor2    = "8888888888888888888888888888888888888888888888888888888888888888";
    static const char *sha_sor2mod = "9999999999999999999999999999999999999999999999999999999999999999";
    static const char *sha_gpat    = "1212121212121212121212121212121212121212121212121212121212121212";
    static const char *sha_smw     = "3333333333333333333333333333333333333333333333333333333333333333";
    static const char *sha_contra  = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

    online_rom_index_free(&ui->roms);
    ui->roms.items = calloc(4, sizeof(online_rom_entry_t));
    if (ui->roms.items) {
        ui->roms.cap = 4;
        ui->roms.count = 4;
        ui->roms.items[0].core = GENESIS;
        strcpy(ui->roms.items[0].path, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md");
        strcpy(ui->roms.items[0].title, "SONIC THE HEDGEHOG 2");
        strcpy(ui->roms.items[0].sha256, sha_sonic2);
        ui->roms.items[1].core = GENESIS;
        strcpy(ui->roms.items[1].path, "sd:/genplus/roms/Streets of Rage 2 (USA).md");
        strcpy(ui->roms.items[1].title, "STREETS OF RAGE 2");
        strcpy(ui->roms.items[1].sha256, sha_sor2);
        ui->roms.items[2].core = SNES;
        strcpy(ui->roms.items[2].path, "sd:/snes9xgx/roms/Super Mario World (USA).sfc");
        strcpy(ui->roms.items[2].title, "SUPER MARIO WORLD");
        strcpy(ui->roms.items[2].sha256, sha_smw);
        ui->roms.items[3].core = NES;
        strcpy(ui->roms.items[3].path, "sd:/fceugx/roms/NES/Contra (USA).nes");
        strcpy(ui->roms.items[3].title, "CONTRA");
        strcpy(ui->roms.items[3].sha256, sha_contra);
    }

    ui->room_count = 4;
    ui->room_sel = 0;
    ui->room_top = 0;
    ui->sys_filter = ONLINE_SYS_ALL;
    ui->mod_filter = ONLINE_FILTER_ALL;
    memset(ui->rooms, 0, sizeof ui->rooms);

    /* Row 0: Classic Genesis room (MATCH) */
    strcpy(ui->rooms[0].id, "gn01"); strcpy(ui->rooms[0].code, "G2S9");
    strcpy(ui->rooms[0].visibility, "public"); strcpy(ui->rooms[0].system, "genesis");
    strcpy(ui->rooms[0].engine, "genplus-gx"); ui->rooms[0].input_bytes = 2;
    strcpy(ui->rooms[0].title, "SONIC HEDGEHOG 2");
    strcpy(ui->rooms[0].rom_sha256, sha_sonic2); strcpy(ui->rooms[0].base_rom_sha256, sha_sonic2);
    strcpy(ui->rooms[0].region, "US-E"); strcpy(ui->rooms[0].mode, "lockstep");
    ui->rooms[0].delay = 2; ui->rooms[0].players = 1; ui->rooms[0].max_players = 2;
    strcpy(ui->rooms[0].host_tag, "SEGA16"); ui->rooms[0].ping_ms = 19;

    /* Row 1: Modded Genesis room (GET MOD) */
    strcpy(ui->rooms[1].id, "gn02"); strcpy(ui->rooms[1].code, "R4B7");
    strcpy(ui->rooms[1].visibility, "public"); strcpy(ui->rooms[1].system, "genesis");
    strcpy(ui->rooms[1].engine, "genplus-gx"); ui->rooms[1].input_bytes = 2;
    strcpy(ui->rooms[1].title, "STREETS RAGE 2");
    strcpy(ui->rooms[1].rom_sha256, sha_sor2mod); strcpy(ui->rooms[1].base_rom_sha256, sha_sor2);
    ui->rooms[1].is_modded = true; ui->rooms[1].patch.present = true;
    strcpy(ui->rooms[1].patch.name, "USER_2P_MOD.BPS");
    strcpy(ui->rooms[1].patch.format, "bps");
    ui->rooms[1].patch.size = 16384;
    strcpy(ui->rooms[1].patch.sha256, sha_gpat);
    ui->rooms[1].patch.available = true;
    strcpy(ui->rooms[1].region, "US-E"); strcpy(ui->rooms[1].mode, "lockstep");
    ui->rooms[1].delay = 2; ui->rooms[1].players = 1; ui->rooms[1].max_players = 2;
    strcpy(ui->rooms[1].host_tag, "CRT_KID"); ui->rooms[1].ping_ms = 27;

    /* Row 2: Classic SNES room (MATCH) */
    strcpy(ui->rooms[2].id, "sn01"); strcpy(ui->rooms[2].code, "S7M4");
    strcpy(ui->rooms[2].visibility, "public"); strcpy(ui->rooms[2].system, "snes");
    strcpy(ui->rooms[2].engine, "snes9xgx"); ui->rooms[2].input_bytes = 2;
    strcpy(ui->rooms[2].title, "SUPER MARIO WORLD");
    strcpy(ui->rooms[2].rom_sha256, sha_smw); strcpy(ui->rooms[2].base_rom_sha256, sha_smw);
    strcpy(ui->rooms[2].region, "US-E"); strcpy(ui->rooms[2].mode, "lockstep");
    ui->rooms[2].delay = 2; ui->rooms[2].players = 1; ui->rooms[2].max_players = 2;
    strcpy(ui->rooms[2].host_tag, "PIXEL99"); ui->rooms[2].ping_ms = 24;

    /* Row 3: Classic NES room (FULL) */
    strcpy(ui->rooms[3].id, "ne01"); strcpy(ui->rooms[3].code, "K7M2");
    strcpy(ui->rooms[3].visibility, "public"); strcpy(ui->rooms[3].system, "nes");
    strcpy(ui->rooms[3].engine, "fceugx"); ui->rooms[3].input_bytes = 1;
    strcpy(ui->rooms[3].title, "CONTRA");
    strcpy(ui->rooms[3].rom_sha256, sha_contra); strcpy(ui->rooms[3].base_rom_sha256, sha_contra);
    strcpy(ui->rooms[3].region, "US-E"); strcpy(ui->rooms[3].mode, "rollback");
    ui->rooms[3].delay = 2; ui->rooms[3].players = 2; ui->rooms[3].max_players = 2;
    strcpy(ui->rooms[3].host_tag, "PVM_DAN"); ui->rooms[3].ping_ms = 22;

    /* Genesis Waiting Room */
    strcpy(ui->active_room.id, "gn01");
    strcpy(ui->active_room.code, "G2S9");
    strcpy(ui->active_room.system, "genesis");
    strcpy(ui->active_room.engine, "genplus-gx");
    ui->active_room.input_bytes = 2;
    strcpy(ui->active_room.title, "SONIC HEDGEHOG 2");
    strcpy(ui->active_room.rom_sha256, sha_sonic2);
    strcpy(ui->active_room.base_rom_sha256, sha_sonic2);
    strcpy(ui->active_room.mode, "lockstep");
    ui->active_room.delay = 2;
    strcpy(ui->active_rom_path, "SD:/GENPLUS/ROMS");

    if (which && !strcmp(which, "genesis-waiting")) {
        ui->screen = ONLINE_SCR_WAITING;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    } else {
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    }
}

void online_ui_load_demo_arcade_state(online_ui_t *ui, const char *which)
{
    online_ui_load_demo_state(ui);

    static const char *sha_mvsc   = "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1";
    static const char *sha_ddp    = "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2";
    static const char *sha_mslug  = "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3";
    static const char *sha_1944   = "d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4";

    online_rom_index_free(&ui->roms);
    ui->roms.items = calloc(3, sizeof(online_rom_entry_t));
    if (ui->roms.items) {
        ui->roms.cap = 3;
        ui->roms.count = 3;
        ui->roms.items[0].core = ARCADE;
        strcpy(ui->roms.items[0].engine, "fbalpha2012_cps2");
        strcpy(ui->roms.items[0].path, "sd:/roms/arcade/cps2/mvsc.zip");
        strcpy(ui->roms.items[0].title, "MARVEL VS CAPCOM");
        strcpy(ui->roms.items[0].sha256, sha_mvsc);

        ui->roms.items[1].core = ARCADE_TATE;
        strcpy(ui->roms.items[1].engine, "fbalpha2012");
        strcpy(ui->roms.items[1].path, "sd:/roms/arcade/TATE/classic/ddonpach.zip");
        strcpy(ui->roms.items[1].title, "DODONPACHI");
        strcpy(ui->roms.items[1].sha256, sha_ddp);

        ui->roms.items[2].core = ARCADE;
        strcpy(ui->roms.items[2].engine, "fbalpha2012_neogeo");
        strcpy(ui->roms.items[2].path, "sd:/roms/arcade/neogeo/mslug.zip");
        strcpy(ui->roms.items[2].title, "METAL SLUG");
        strcpy(ui->roms.items[2].sha256, sha_mslug);
    }

    ui->room_count = 4;
    ui->room_sel = 0;
    ui->room_top = 0;
    ui->sys_filter = ONLINE_SYS_ALL;
    ui->mod_filter = ONLINE_FILTER_ALL;
    memset(ui->rooms, 0, sizeof ui->rooms);

    /* Row 0: Horizontal CPS2 Arcade room ([ARC], MATCH) */
    strcpy(ui->rooms[0].id, "ar01"); strcpy(ui->rooms[0].code, "C2V8");
    strcpy(ui->rooms[0].visibility, "public"); strcpy(ui->rooms[0].system, "arcade");
    strcpy(ui->rooms[0].engine, "fbalpha2012_cps2"); strcpy(ui->rooms[0].orientation, "horizontal");
    ui->rooms[0].input_bytes = 2;
    strcpy(ui->rooms[0].title, "MARVEL VS CAPCOM");
    strcpy(ui->rooms[0].rom_sha256, sha_mvsc); strcpy(ui->rooms[0].base_rom_sha256, sha_mvsc);
    strcpy(ui->rooms[0].region, "US-E"); strcpy(ui->rooms[0].mode, "lockstep");
    ui->rooms[0].delay = 2; ui->rooms[0].players = 1; ui->rooms[0].max_players = 2;
    strcpy(ui->rooms[0].host_tag, "CAB240"); ui->rooms[0].ping_ms = 18;

    /* Row 1: TATE Vertical Arcade room ([TATE], MATCH) */
    strcpy(ui->rooms[1].id, "ta01"); strcpy(ui->rooms[1].code, "T9D4");
    strcpy(ui->rooms[1].visibility, "public"); strcpy(ui->rooms[1].system, "tate");
    strcpy(ui->rooms[1].engine, "fbalpha2012"); strcpy(ui->rooms[1].orientation, "tate");
    ui->rooms[1].input_bytes = 2;
    strcpy(ui->rooms[1].title, "DODONPACHI");
    strcpy(ui->rooms[1].rom_sha256, sha_ddp); strcpy(ui->rooms[1].base_rom_sha256, sha_ddp);
    strcpy(ui->rooms[1].region, "US-E"); strcpy(ui->rooms[1].mode, "lockstep");
    ui->rooms[1].delay = 2; ui->rooms[1].players = 1; ui->rooms[1].max_players = 2;
    strcpy(ui->rooms[1].host_tag, "SHMUP97"); ui->rooms[1].ping_ms = 26;

    /* Row 2: Horizontal Neo Geo Arcade room ([ARC], MATCH) */
    strcpy(ui->rooms[2].id, "ar02"); strcpy(ui->rooms[2].code, "N4M6");
    strcpy(ui->rooms[2].visibility, "public"); strcpy(ui->rooms[2].system, "arcade");
    strcpy(ui->rooms[2].engine, "fbalpha2012_neogeo"); strcpy(ui->rooms[2].orientation, "horizontal");
    ui->rooms[2].input_bytes = 2;
    strcpy(ui->rooms[2].title, "METAL SLUG");
    strcpy(ui->rooms[2].rom_sha256, sha_mslug); strcpy(ui->rooms[2].base_rom_sha256, sha_mslug);
    strcpy(ui->rooms[2].region, "US-E"); strcpy(ui->rooms[2].mode, "lockstep");
    ui->rooms[2].delay = 2; ui->rooms[2].players = 1; ui->rooms[2].max_players = 2;
    strcpy(ui->rooms[2].host_tag, "NEO_MVS"); ui->rooms[2].ping_ms = 23;

    /* Row 3: TATE MAME 2003-Plus room ([TATE], NO ROM) */
    strcpy(ui->rooms[3].id, "ta02"); strcpy(ui->rooms[3].code, "M5K3");
    strcpy(ui->rooms[3].visibility, "public"); strcpy(ui->rooms[3].system, "tate");
    strcpy(ui->rooms[3].engine, "mame2003_plus"); strcpy(ui->rooms[3].orientation, "tate");
    ui->rooms[3].input_bytes = 2;
    strcpy(ui->rooms[3].title, "ESP RA.DE.");
    strcpy(ui->rooms[3].rom_sha256, sha_1944); strcpy(ui->rooms[3].base_rom_sha256, sha_1944);
    strcpy(ui->rooms[3].region, "US-E"); strcpy(ui->rooms[3].mode, "lockstep");
    ui->rooms[3].delay = 2; ui->rooms[3].players = 1; ui->rooms[3].max_players = 2;
    strcpy(ui->rooms[3].host_tag, "PVM_DAN"); ui->rooms[3].ping_ms = 31;

    /* Arcade Waiting Room */
    strcpy(ui->active_room.id, "ar01");
    strcpy(ui->active_room.code, "C2V8");
    strcpy(ui->active_room.system, (which && !strcmp(which, "tate-waiting")) ? "tate" : "arcade");
    strcpy(ui->active_room.engine, (which && !strcmp(which, "tate-waiting")) ? "fbalpha2012" : "fbalpha2012_cps2");
    strcpy(ui->active_room.orientation, (which && !strcmp(which, "tate-waiting")) ? "tate" : "horizontal");
    ui->active_room.input_bytes = 2;
    strcpy(ui->active_room.title, (which && !strcmp(which, "tate-waiting")) ? "DODONPACHI" : "MARVEL VS CAPCOM");
    strcpy(ui->active_room.rom_sha256, (which && !strcmp(which, "tate-waiting")) ? sha_ddp : sha_mvsc);
    strcpy(ui->active_room.base_rom_sha256, ui->active_room.rom_sha256);
    strcpy(ui->active_room.mode, "lockstep");
    ui->active_room.delay = 2;
    strcpy(ui->active_rom_path, (which && !strcmp(which, "tate-waiting"))
                                ? "SD:/ROMS/ARCADE/TATE/CLASSIC"
                                : "SD:/ROMS/ARCADE/CPS2");

    if (which && (!strcmp(which, "arcade-waiting") || !strcmp(which, "tate-waiting"))) {
        ui->tate_ui = !strcmp(which, "tate-waiting");
        ui->screen = ONLINE_SCR_WAITING;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    } else {
        ui->tate_ui = false;
        ui->screen = ONLINE_SCR_LOBBIES;
        ui->tab = ONLINE_TAB_LOBBIES;
        ui->popup = ONLINE_POPUP_NONE;
    }
}

static void load_unified_demo_lobby_rooms(online_ui_t *ui)
{
    online_ui_load_demo_state(ui);

    static const char *sha_smw    = "3333333333333333333333333333333333333333333333333333333333333333";
    static const char *sha_mvsc   = "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1";
    static const char *sha_mslug  = "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3";
    static const char *sha_ddp    = "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2";
    static const char *sha_19xx   = "e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5";
    static const char *sha_esp    = "f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6f6";
    static const char *sha_ketsui = "1919191919191919191919191919191919191919191919191919191919191919";

    online_rom_index_free(&ui->roms);
    ui->roms.items = calloc(5, sizeof(online_rom_entry_t));
    if (ui->roms.items) {
        ui->roms.cap = 5;
        ui->roms.count = 5;
        ui->roms.items[0].core = SNES;
        strcpy(ui->roms.items[0].path, "sd:/snes9xgx/roms/Super Mario World (USA).sfc");
        strcpy(ui->roms.items[0].title, "SUPER MARIO WORLD");
        strcpy(ui->roms.items[0].sha256, sha_smw);

        ui->roms.items[1].core = ARCADE;
        strcpy(ui->roms.items[1].engine, "fbalpha2012_cps2");
        strcpy(ui->roms.items[1].path, "sd:/roms/arcade/cps2/mvsc.zip");
        strcpy(ui->roms.items[1].title, "MARVEL VS CAPCOM");
        strcpy(ui->roms.items[1].sha256, sha_mvsc);

        ui->roms.items[2].core = ARCADE;
        strcpy(ui->roms.items[2].engine, "fbalpha2012_neogeo");
        strcpy(ui->roms.items[2].path, "sd:/roms/arcade/neogeo/mslug.zip");
        strcpy(ui->roms.items[2].title, "METAL SLUG");
        strcpy(ui->roms.items[2].sha256, sha_mslug);

        ui->roms.items[3].core = ARCADE_TATE;
        strcpy(ui->roms.items[3].engine, "fbalpha2012");
        strcpy(ui->roms.items[3].path, "sd:/roms/arcade/TATE/classic/ddonpach.zip");
        strcpy(ui->roms.items[3].title, "DODONPACHI");
        strcpy(ui->roms.items[3].sha256, sha_ddp);

        ui->roms.items[4].core = ARCADE_TATE;
        strcpy(ui->roms.items[4].engine, "fbalpha2012_cps2");
        strcpy(ui->roms.items[4].path, "sd:/roms/arcade/TATE/cps2/19xx.zip");
        strcpy(ui->roms.items[4].title, "19XX: WAR DESTINY");
        strcpy(ui->roms.items[4].sha256, sha_19xx);
    }

    /* Unified live room list: SNES (1), ARC (2), TATE (4), 0 NES, 0 GEN.
     * Dynamic live-only tab bar is ALWAYS: [ALL] [SNES] [ARC] [TATE]. */
    ui->room_count = 7;
    ui->room_sel = 0;
    ui->room_top = 0;
    ui->mod_filter = ONLINE_FILTER_ALL;
    memset(ui->rooms, 0, sizeof ui->rooms);

    /* Room 0: Horizontal SNES (MATCH) */
    strcpy(ui->rooms[0].id, "sn01"); strcpy(ui->rooms[0].code, "S7M4");
    strcpy(ui->rooms[0].visibility, "public"); strcpy(ui->rooms[0].system, "snes");
    strcpy(ui->rooms[0].engine, "snes9xgx"); strcpy(ui->rooms[0].orientation, "horizontal");
    ui->rooms[0].input_bytes = 2;
    strcpy(ui->rooms[0].title, "SUPER MARIO WORLD");
    strcpy(ui->rooms[0].rom_sha256, sha_smw); strcpy(ui->rooms[0].base_rom_sha256, sha_smw);
    strcpy(ui->rooms[0].region, "US-E"); strcpy(ui->rooms[0].mode, "lockstep");
    ui->rooms[0].delay = 2; ui->rooms[0].players = 1; ui->rooms[0].max_players = 2;
    strcpy(ui->rooms[0].host_tag, "CRT_KID"); ui->rooms[0].ping_ms = 21;

    /* Room 1: Horizontal Arcade CPS2 (MATCH) */
    strcpy(ui->rooms[1].id, "ar01"); strcpy(ui->rooms[1].code, "C2V8");
    strcpy(ui->rooms[1].visibility, "public"); strcpy(ui->rooms[1].system, "arcade");
    strcpy(ui->rooms[1].engine, "fbalpha2012_cps2"); strcpy(ui->rooms[1].orientation, "horizontal");
    ui->rooms[1].input_bytes = 2;
    strcpy(ui->rooms[1].title, "MARVEL VS CAPCOM");
    strcpy(ui->rooms[1].rom_sha256, sha_mvsc); strcpy(ui->rooms[1].base_rom_sha256, sha_mvsc);
    strcpy(ui->rooms[1].region, "US-E"); strcpy(ui->rooms[1].mode, "lockstep");
    ui->rooms[1].delay = 2; ui->rooms[1].players = 1; ui->rooms[1].max_players = 2;
    strcpy(ui->rooms[1].host_tag, "CAB240"); ui->rooms[1].ping_ms = 18;

    /* Room 2: Horizontal Arcade Neo Geo (MATCH) */
    strcpy(ui->rooms[2].id, "ar02"); strcpy(ui->rooms[2].code, "N4M6");
    strcpy(ui->rooms[2].visibility, "public"); strcpy(ui->rooms[2].system, "arcade");
    strcpy(ui->rooms[2].engine, "fbalpha2012_neogeo"); strcpy(ui->rooms[2].orientation, "horizontal");
    ui->rooms[2].input_bytes = 2;
    strcpy(ui->rooms[2].title, "METAL SLUG");
    strcpy(ui->rooms[2].rom_sha256, sha_mslug); strcpy(ui->rooms[2].base_rom_sha256, sha_mslug);
    strcpy(ui->rooms[2].region, "US-E"); strcpy(ui->rooms[2].mode, "lockstep");
    ui->rooms[2].delay = 2; ui->rooms[2].players = 1; ui->rooms[2].max_players = 2;
    strcpy(ui->rooms[2].host_tag, "NEO_MVS"); ui->rooms[2].ping_ms = 24;

    /* Room 3: TATE FBA2012 (MATCH) */
    strcpy(ui->rooms[3].id, "ta01"); strcpy(ui->rooms[3].code, "T9D4");
    strcpy(ui->rooms[3].visibility, "public"); strcpy(ui->rooms[3].system, "tate");
    strcpy(ui->rooms[3].engine, "fbalpha2012"); strcpy(ui->rooms[3].orientation, "tate");
    ui->rooms[3].input_bytes = 2;
    strcpy(ui->rooms[3].title, "DODONPACHI");
    strcpy(ui->rooms[3].rom_sha256, sha_ddp); strcpy(ui->rooms[3].base_rom_sha256, sha_ddp);
    strcpy(ui->rooms[3].region, "US-E"); strcpy(ui->rooms[3].mode, "lockstep");
    ui->rooms[3].delay = 2; ui->rooms[3].players = 1; ui->rooms[3].max_players = 2;
    strcpy(ui->rooms[3].host_tag, "SHMUP97"); ui->rooms[3].ping_ms = 22;

    /* Room 4: TATE CPS2 (MATCH) */
    strcpy(ui->rooms[4].id, "ta02"); strcpy(ui->rooms[4].code, "C2X8");
    strcpy(ui->rooms[4].visibility, "public"); strcpy(ui->rooms[4].system, "tate");
    strcpy(ui->rooms[4].engine, "fbalpha2012_cps2"); strcpy(ui->rooms[4].orientation, "tate");
    ui->rooms[4].input_bytes = 2;
    strcpy(ui->rooms[4].title, "19XX WAR DESTINY");
    strcpy(ui->rooms[4].rom_sha256, sha_19xx); strcpy(ui->rooms[4].base_rom_sha256, sha_19xx);
    strcpy(ui->rooms[4].region, "US-E"); strcpy(ui->rooms[4].mode, "lockstep");
    ui->rooms[4].delay = 2; ui->rooms[4].players = 1; ui->rooms[4].max_players = 2;
    strcpy(ui->rooms[4].host_tag, "CAVE240"); ui->rooms[4].ping_ms = 19;

    /* Room 5: TATE MAME2003+ (NO ROM) */
    strcpy(ui->rooms[5].id, "ta03"); strcpy(ui->rooms[5].code, "M5K3");
    strcpy(ui->rooms[5].visibility, "public"); strcpy(ui->rooms[5].system, "tate");
    strcpy(ui->rooms[5].engine, "mame2003_plus"); strcpy(ui->rooms[5].orientation, "tate");
    ui->rooms[5].input_bytes = 2;
    strcpy(ui->rooms[5].title, "ESP RA.DE.");
    strcpy(ui->rooms[5].rom_sha256, sha_esp); strcpy(ui->rooms[5].base_rom_sha256, sha_esp);
    strcpy(ui->rooms[5].region, "US-E"); strcpy(ui->rooms[5].mode, "lockstep");
    ui->rooms[5].delay = 2; ui->rooms[5].players = 1; ui->rooms[5].max_players = 2;
    strcpy(ui->rooms[5].host_tag, "PVM_DAN"); ui->rooms[5].ping_ms = 31;

    /* Room 6: TATE FBA2012 (FULL) */
    strcpy(ui->rooms[6].id, "ta04"); strcpy(ui->rooms[6].code, "K7Q2");
    strcpy(ui->rooms[6].visibility, "public"); strcpy(ui->rooms[6].system, "tate");
    strcpy(ui->rooms[6].engine, "fbalpha2012"); strcpy(ui->rooms[6].orientation, "tate");
    ui->rooms[6].input_bytes = 2;
    strcpy(ui->rooms[6].title, "KETSUI");
    strcpy(ui->rooms[6].rom_sha256, sha_ketsui); strcpy(ui->rooms[6].base_rom_sha256, sha_ketsui);
    strcpy(ui->rooms[6].region, "US-E"); strcpy(ui->rooms[6].mode, "lockstep");
    ui->rooms[6].delay = 2; ui->rooms[6].players = 2; ui->rooms[6].max_players = 2;
    strcpy(ui->rooms[6].host_tag, "ARC_99"); ui->rooms[6].ping_ms = 27;
}

void online_ui_load_demo_tate_state(online_ui_t *ui, const char *which)
{
    load_unified_demo_lobby_rooms(ui);
    online_ui_set_tate_mode(ui, true);
    ui->entered_from_tate = false; /* TATE rooms are live, so TATE tab is dynamically present */

    static const char *sha_ddp = "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2";
    ui->host_rom_idx = 3; /* DoDonPachi (ARCADE_TATE) */

    /* TATE Waiting Room */
    strcpy(ui->active_room.id, "ta01");
    strcpy(ui->active_room.code, "T9D4");
    strcpy(ui->active_room.visibility, "public");
    strcpy(ui->active_room.system, "tate");
    strcpy(ui->active_room.engine, "fbalpha2012");
    strcpy(ui->active_room.orientation, "tate");
    ui->active_room.input_bytes = 2;
    strcpy(ui->active_room.title, "DODONPACHI");
    strcpy(ui->active_room.rom_sha256, sha_ddp);
    strcpy(ui->active_room.base_rom_sha256, sha_ddp);
    strcpy(ui->active_room.region, "US-E");
    strcpy(ui->active_room.video_timing, "ntsc");
    strcpy(ui->active_room.mode, "lockstep");
    ui->active_room.delay = 2;
    strcpy(ui->active_rom_path, "SD:/ROMS/ARCADE/TATE/CLASSIC");
    ui->base_rom_verified = true;
    ui->rom_verified = true;

    strcpy(ui->active_room.players[1].handle, "SHMUP97#3041");
    strcpy(ui->active_room.players[1].tag, "SHMUP97");
    strcpy(ui->active_room.players[1].discriminator, "3041");

    strcpy(ui->pause.title, "DODONPACHI");
    strcpy(ui->pause.peer_tag, "SHMUP97");
    strcpy(ui->pause.mode_label, "2P TATE");
    strcpy(ui->pause.net_label, "LOCKSTEP 2F");

    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
    ui->popup = ONLINE_POPUP_NONE;
    if (which && !strcmp(which, "tate-waiting")) {
        ui->screen = ONLINE_SCR_WAITING;
    } else if (which && !strcmp(which, "tate-code")) {
        strcpy(ui->code_buf, "T9D");
        ui->popup = ONLINE_POPUP_CODE;
    } else if (which && !strcmp(which, "tate-host")) {
        ui->popup = ONLINE_POPUP_HOST;
        ui->host_row = 0;
    } else if (which && !strcmp(which, "tate-tag")) {
        ui->screen = ONLINE_SCR_TAG_SETUP;
        ui->tab = ONLINE_TAB_PROFILE;
    } else if (which && !strcmp(which, "tate-pause")) {
        ui->screen = ONLINE_SCR_PAUSE;
    }
}

void online_ui_load_demo_horiz_dynamic_state(online_ui_t *ui)
{
    load_unified_demo_lobby_rooms(ui);
    online_ui_set_tate_mode(ui, false);
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
    ui->popup = ONLINE_POPUP_NONE;
}

void online_ui_load_demo_lounge_state(online_ui_t *ui, const char *which)
{
    bool is_tate = (which && !strncmp(which, "tate-", 5));
    load_unified_demo_lobby_rooms(ui);
    online_ui_set_tate_mode(ui, is_tate);
    ui->entered_from_tate = is_tate;

    snprintf(ui->lounge_announcement, sizeof ui->lounge_announcement,
             "v2.5.2 LIVE: Scanline Lounge chat word-wrap fix & rock-solid USB controller support - Check for Updates!");

    online_lounge_ring_init(&ui->lobby_chat, "lobby");
    online_lounge_ring_init(&ui->room_chat, "room:sn01");

    static const struct {
        uint32_t id;
        lounge_msg_kind_t kind;
        const char *nick;
        const char *text;
        const char *room_id;
        const char *sys;
        const char *title;
    } demo_msgs[] = {
        { 1, LOUNGE_MSG_NEWS,   "NEWS",    "v2.5.2 LIVE: Scanline Lounge chat word-wrap fix & rock-solid USB controller support \xe2\x80\x94 Check for Updates!", "", "", "" },
        { 2, LOUNGE_MSG_SYS,    "sys",     "Welcome to #lobby (240p CRT IRC Lounge)", "", "", "" },
        { 3, LOUNGE_MSG_CHAT,   "CRT_KID", "Anyone down for SNES or CPS2?", "", "", "" },
        { 4, LOUNGE_MSG_ROOM,   "CRT_KID", "OPENED SNES: SUPER MARIO WORLD [S7M4]", "sn01", "snes", "SUPER MARIO WORLD" },
        { 5, LOUNGE_MSG_ROOM,   "SHMUP97", "OPENED TATE: DODONPACHI [T9D4]", "ta01", "tate", "DODONPACHI" },
        { 6, LOUNGE_MSG_ACTION, "JOEL",    "is ready for 240p CRT netplay!", "", "", "" },
        { 7, LOUNGE_MSG_CHAT,   "JOEL",    "GGs! Jumping in right now!", "", "", "" },
        { 8, LOUNGE_MSG_INVITE, "CAB240",  "MARVEL VS CAPCOM [C2V8] - come fight!", "ar01", "arcade", "MARVEL VS CAPCOM" },
    };
    for (size_t i = 0; i < sizeof demo_msgs / sizeof demo_msgs[0]; i++) {
        lounge_msg_t m;
        memset(&m, 0, sizeof m);
        m.id = demo_msgs[i].id;
        m.kind = demo_msgs[i].kind;
        snprintf(m.nick, sizeof m.nick, "%s", demo_msgs[i].nick);
        snprintf(m.text, sizeof m.text, "%s", demo_msgs[i].text);
        snprintf(m.room_id, sizeof m.room_id, "%s", demo_msgs[i].room_id);
        snprintf(m.system, sizeof m.system, "%s", demo_msgs[i].sys);
        snprintf(m.title, sizeof m.title, "%s", demo_msgs[i].title);
        online_lounge_ring_append(&ui->lobby_chat, &m);
    }

    ui->online_player_count = 4;
    memset(ui->online_players, 0, sizeof ui->online_players);
    strcpy(ui->online_players[0].nick, "JOEL");
    strcpy(ui->online_players[0].status, "lobby");
    strcpy(ui->online_players[0].region, "US-E");

    strcpy(ui->online_players[1].nick, "CRT_KID");
    strcpy(ui->online_players[1].status, "hosting");
    strcpy(ui->online_players[1].game, "SUPER MARIO WORLD");
    strcpy(ui->online_players[1].room_id, "sn01");
    strcpy(ui->online_players[1].region, "US-E");

    strcpy(ui->online_players[2].nick, "SHMUP97");
    strcpy(ui->online_players[2].status, "hosting");
    strcpy(ui->online_players[2].game, "DODONPACHI");
    strcpy(ui->online_players[2].room_id, "ta01");
    strcpy(ui->online_players[2].region, "US-W");

    strcpy(ui->online_players[3].nick, "PVM_DAN");
    strcpy(ui->online_players[3].status, "in_match");
    strcpy(ui->online_players[3].game, "KETSUI");
    strcpy(ui->online_players[3].region, "EU");

    ui->online_sel = 1;
    ui->online_top = 0;
    ui->chat_unread = 3;
    ui->chat_on_room = false;
    ui->chat_focus_history = false;
    ui->chat_scroll = 0;
    ui->chat_input[0] = 0;
    ui->chat_cursor = 0;
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ROOMS;
    ui->popup = ONLINE_POPUP_NONE;

    if (!which) return;
    const char *sub = is_tate ? (which + 5) : which;
    if (!strcmp(sub, "lounge-chat")) {
        ui->tab = ONLINE_TAB_CHAT;
        ui->chat_unread = 0;
        ui->chat_focus_history = true;
        ui->chat_sel = is_tate ? 4 : 7; /* highlight [ROOM] / [INVITE] card */
    } else if (!strcmp(sub, "lounge-quickchat")) {
        ui->tab = ONLINE_TAB_CHAT;
        ui->chat_unread = 0;
        ui->in_room = true;
        ui->popup = ONLINE_POPUP_QUICKCHAT;
        ui->quickchat_sel = 0;
    } else if (!strcmp(sub, "lounge-osk")) {
        ui->tab = ONLINE_TAB_CHAT;
        ui->chat_unread = 0;
        strcpy(ui->chat_input, "GGs! Rematch?");
        ui->chat_cursor = (int)strlen(ui->chat_input);
        ui->popup = ONLINE_POPUP_OSK;
        ui->osk_r = 1;
        ui->osk_c = 4;
    } else if (!strcmp(sub, "lounge-online")) {
        ui->tab = ONLINE_TAB_ONLINE;
    } else if (!strcmp(sub, "lounge-room-jump")) {
        ui->tab = ONLINE_TAB_CHAT;
        ui->chat_unread = 0;
        ui->chat_focus_history = true;
        ui->chat_sel = 3; /* [ROOM] SUPER MARIO WORLD [S7M4] */
        online_ui_handle_input(ui, OK_A, false);
    }
}

/* ---------------- Stage 6: Game Action Popup & Per-Game Mods Picker -------- */

static void game_popup_rebuild_actions(game_popup_t *gp)
{
    gp->action_count = 0;
    gp->actions[gp->action_count++] = GAME_ACT_PLAY;
    if (gp->has_mods)
        gp->actions[gp->action_count++] = GAME_ACT_MODS;
    if (gp->has_online)
        gp->actions[gp->action_count++] = GAME_ACT_PLAY_ONLINE;
    gp->actions[gp->action_count++] = GAME_ACT_BACK;
    if (gp->action_sel >= gp->action_count) gp->action_sel = 0;
}

void game_popup_refresh_matches(game_popup_t *gp)
{
    if (!gp) return;
    gp->matched_count = online_patch_filter_for_game(
        &gp->patches, gp->game_title, gp->rom_path,
        gp->matched_idx, ONLINE_MAX_PATCHES);
    if (gp->mod_sel > gp->matched_count) gp->mod_sel = 0;
    gp->mod_top = 0;
}

bool game_popup_core_has_online(enum core core)
{
    return core == NES || core == SNES || core == GENESIS ||
           core == ARCADE || core == ARCADE_TATE;
}

bool game_popup_should_open_on_a(const game_popup_t *gp)
{
    return gp && (gp->has_online || gp->matched_count > 0);
}

bool game_popup_should_open_on_a_for_rom(enum core core, const char *game_title,
                                         const char *rom_path, bool scan_sd)
{
    if (game_popup_core_has_online(core)) return true;
    if (!scan_sd || !online_patch_system_slug(core)) return false;
    return online_patch_find_for_rom(core, game_title, rom_path, NULL, NULL, 0) > 0;
}

void game_popup_init(game_popup_t *gp, enum core core, const char *game_title,
                     const char *rom_path, const char *detail, bool scan_sd)
{
    memset(gp, 0, sizeof *gp);
    gp->core = core;
    snprintf(gp->game_title, sizeof gp->game_title, "%s",
             (game_title && *game_title) ? game_title : "UNTITLED");
    snprintf(gp->rom_path, sizeof gp->rom_path, "%s", rom_path ? rom_path : "");
    snprintf(gp->system_tag, sizeof gp->system_tag, "%s",
             ((unsigned)core < CORES && systems[core].tag) ? systems[core].tag : "ROM");
    snprintf(gp->detail, sizeof gp->detail, "%s", detail ? detail : "");

    gp->has_mods = (online_patch_system_slug(core) != NULL);
    gp->has_online = game_popup_core_has_online(core);
    gp->view = GAME_POPUP_VIEW_ACTIONS;
    gp->result = GAME_POPUP_RES_OPEN;

    online_patch_index_init(&gp->patches);
    if (scan_sd && gp->has_mods) {
        gp->matched_count = online_patch_find_for_rom(
            core, gp->game_title, gp->rom_path,
            &gp->patches, gp->matched_idx, ONLINE_MAX_PATCHES);
        if (gp->matched_count > ONLINE_MAX_PATCHES)
            gp->matched_count = ONLINE_MAX_PATCHES;
    }
    game_popup_rebuild_actions(gp);
}

void game_popup_free(game_popup_t *gp)
{
    if (!gp) return;
    online_patch_index_free(&gp->patches);
    gp->matched_count = 0;
}

static int game_popup_mods_row_count(const game_popup_t *gp)
{
    if (gp->browse_all) {
        /* All patches + 1 "BACK TO MATCHED" row */
        return gp->patches.count + 1;
    }
    /* Matched patches + 1 "BROWSE ALL PATCHES" row */
    return gp->matched_count + 1;
}

static const online_patch_entry_t *game_popup_selected_patch(const game_popup_t *gp,
                                                             char *mod_label_out,
                                                             size_t mod_label_cap)
{
    if (mod_label_out && mod_label_cap) mod_label_out[0] = 0;
    if (gp->browse_all) {
        if (gp->mod_sel >= 0 && gp->mod_sel < gp->patches.count) {
            const online_patch_entry_t *pe = &gp->patches.items[gp->mod_sel];
            char mname[64];
            if (online_patch_match_game(pe, gp->game_title, gp->rom_path,
                                        mname, sizeof mname) != ONLINE_PATCH_MATCH_NONE && mname[0]) {
                if (mod_label_out && mod_label_cap)
                    snprintf(mod_label_out, mod_label_cap, "%s", mname);
            } else if (mod_label_out && mod_label_cap) {
                snprintf(mod_label_out, mod_label_cap, "%s", pe->display_name);
            }
            return pe;
        }
        return NULL;
    }
    if (gp->mod_sel >= 0 && gp->mod_sel < gp->matched_count) {
        int idx = gp->matched_idx[gp->mod_sel];
        if (idx >= 0 && idx < gp->patches.count) {
            const online_patch_entry_t *pe = &gp->patches.items[idx];
            if (mod_label_out && mod_label_cap) {
                online_patch_match_game(pe, gp->game_title, gp->rom_path,
                                        mod_label_out, mod_label_cap);
                if (!mod_label_out[0])
                    snprintf(mod_label_out, mod_label_cap, "%s", pe->display_name);
            }
            return pe;
        }
    }
    return NULL;
}

void game_popup_handle_input(game_popup_t *gp, int keys)
{
    if (!gp || gp->result != GAME_POPUP_RES_OPEN || !keys) return;

    if (gp->view == GAME_POPUP_VIEW_ACTIONS) {
        if (keys & OK_B) {
            gp->result = GAME_POPUP_RES_BACK;
            return;
        }
        if ((keys & OK_UP) && gp->action_count > 0) {
            gp->action_sel = (gp->action_sel + gp->action_count - 1) % gp->action_count;
            return;
        }
        if ((keys & OK_DOWN) && gp->action_count > 0) {
            gp->action_sel = (gp->action_sel + 1) % gp->action_count;
            return;
        }
        if (keys & OK_A) {
            game_action_id_t act = gp->actions[gp->action_sel];
            if (act == GAME_ACT_PLAY) {
                gp->result = GAME_POPUP_RES_PLAY_CLEAN;
            } else if (act == GAME_ACT_MODS) {
                gp->view = GAME_POPUP_VIEW_MODS;
                gp->browse_all = false;
                gp->mod_sel = 0;
                gp->mod_top = 0;
            } else if (act == GAME_ACT_PLAY_ONLINE) {
                gp->result = GAME_POPUP_RES_PLAY_ONLINE;
            } else {
                gp->result = GAME_POPUP_RES_BACK;
            }
        }
        return;
    }

    /* GAME_POPUP_VIEW_MODS */
    int total = game_popup_mods_row_count(gp);
    int vis = 4;

    if (keys & OK_B) {
        if (gp->browse_all) {
            gp->browse_all = false;
            gp->mod_sel = 0;
            gp->mod_top = 0;
        } else {
            gp->view = GAME_POPUP_VIEW_ACTIONS;
        }
        return;
    }
    if ((keys & OK_UP) && total > 0) {
        gp->mod_sel = (gp->mod_sel + total - 1) % total;
    } else if ((keys & OK_DOWN) && total > 0) {
        gp->mod_sel = (gp->mod_sel + 1) % total;
    } else if (keys & OK_A) {
        char mlabel[64];
        const online_patch_entry_t *pe = game_popup_selected_patch(gp, mlabel, sizeof mlabel);
        if (pe) {
            snprintf(gp->chosen_patch_path, sizeof gp->chosen_patch_path, "%s", pe->path);
            snprintf(gp->chosen_mod_label, sizeof gp->chosen_mod_label, "%s", mlabel);
            gp->result = GAME_POPUP_RES_PLAY_MOD;
            return;
        }
        /* Footer toggle row: BROWSE ALL PATCHES <-> BACK TO MATCHED */
        if (!gp->browse_all) {
            gp->browse_all = true;
            gp->mod_sel = 0;
            gp->mod_top = 0;
        } else {
            gp->browse_all = false;
            gp->mod_sel = 0;
            gp->mod_top = 0;
        }
        return;
    } else if ((keys & (OK_PLUS | OK_ONE)) && gp->has_online) {
        char mlabel[64];
        const online_patch_entry_t *pe = game_popup_selected_patch(gp, mlabel, sizeof mlabel);
        if (pe && pe->size <= ONLINE_PATCH_MAX_SIZE) {
            snprintf(gp->chosen_patch_path, sizeof gp->chosen_patch_path, "%s", pe->path);
            snprintf(gp->chosen_mod_label, sizeof gp->chosen_mod_label, "%s", mlabel);
            gp->result = GAME_POPUP_RES_HOST_MOD;
            return;
        }
    }

    if (gp->mod_sel < gp->mod_top) gp->mod_top = gp->mod_sel;
    if (gp->mod_sel >= gp->mod_top + vis) gp->mod_top = gp->mod_sel - vis + 1;
}

static void draw_game_action_view(const game_popup_t *gp, online_canvas_t *c)
{
    const bool tate = c->rot90;
    const int mx = tate ? 20 : 30;
    const int mw = tate ? 200 : 260;
    const int mh = tate ? 188 : 176;
    const int my = tate ? 66 : 32;

    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);

    /* Header bar */
    c_vgrad(c, mx + 2, my + 2, mw - 4, 22, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 24, mw - 4, OP_LINE);

    int badge_w = c_narrow_width(gp->system_tag) + 12;
    if (badge_w < 28) badge_w = 28;
    int max_title_chars = (mw - badge_w - 22) / 8;
    if (max_title_chars < 8) max_title_chars = 8;
    c_text8(c, mx + 10, my + 9, gp->game_title, OP_GOLD, true, max_title_chars);
    c_micro_badge(c, mx + mw - badge_w - 8, my + 7, badge_w, 11,
                  gp->system_tag, OP_AMBER_BG, OP_GOLD, OP_GOLD_HI);

    /* Metadata subtitle strip */
    char sub[80];
    if (gp->core == ARCADE || gp->core == ARCADE_TATE) {
        const char *aeng = online_arcade_engine_for_path(gp->core, gp->rom_path);
        const char *elbl = aeng ? online_engine_short_label(aeng) : "ARCADE";
        snprintf(sub, sizeof sub, "ZIP ROM \xc2\xb7 %s \xc2\xb7 %s",
                 elbl, gp->core == ARCADE_TATE ? "TATE 240P" : "240P NTSC");
    } else if (gp->has_online) {
        snprintf(sub, sizeof sub, "CLEAN ROM \xc2\xb7 %s \xc2\xb7 240P NTSC",
                 gp->core == GENESIS ? "GENPLUS-GX"
                                     : (gp->core == SNES ? "SNES9XGX" : "FCEUGX"));
    } else if (gp->has_mods) {
        const char *slug = online_patch_system_slug(gp->core);
        snprintf(sub, sizeof sub, "CLEAN ROM \xc2\xb7 SD:/PATCHES/%s", slug ? slug : "ROM");
    } else {
        snprintf(sub, sizeof sub, "%s", gp->detail[0] ? gp->detail : "OFFICIAL LAUNCH \xc2\xb7 240P");
    }
    c_narrow_clipped(c, mx + 10, my + 29, sub, OP_DIM, false, mw - 20);
    c_hline(c, mx + 8, my + 39, mw - 16, OP_SUBLINE);

    /* Action rows */
    const int row_h = tate ? 26 : 24;
    const int gap = tate ? 4 : 4;
    int total_h = gp->action_count * row_h + (gp->action_count - 1) * gap;
    int avail_y0 = my + 43;
    int avail_h = (my + mh - 22) - avail_y0;
    int ry = avail_y0 + (avail_h > total_h ? (avail_h - total_h) / 2 : 0);

    for (int i = 0; i < gp->action_count; i++) {
        game_action_id_t act = gp->actions[i];
        bool sel = (i == gp->action_sel);
        if (sel) {
            c_bevel_box(c, mx + 10, ry, mw - 20, row_h, OP_SEL_HI, OP_SEL_LO,
                        OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
            c_fill(c, mx + 11, ry + 1, 2, row_h - 2, OP_GOLD_HI);
        } else {
            c_bevel_box(c, mx + 10, ry, mw - 20, row_h, OP_BAND, OP_CARD_LO,
                        OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
        }

        char label[36];
        const char *desc = "";
        const char *pill = NULL;
        int pill_bg = OP_AMBER_BG, pill_bd = OP_LINE, pill_tc = OP_GOLD;

        if (act == GAME_ACT_PLAY) {
            strcpy(label, "PLAY");
            desc = tate ? "OFFICIAL ROM" : "LAUNCH CLEAN OFFICIAL ROM";
            pill = "OFFLINE";
            pill_bg = OP_GREEN_BG; pill_bd = OP_GREEN; pill_tc = OP_GREEN_HI;
        } else if (act == GAME_ACT_MODS) {
            if (gp->matched_count > 0)
                snprintf(label, sizeof label, "MODS (%d)", gp->matched_count);
            else
                strcpy(label, "MODS");
            desc = tate ? "IPS/BPS PATCHES" : "SOFT-PATCH IN RAM \xc2\xb7 ROM SAFE";
            if (gp->matched_count > 0) {
                pill = "READY";
                pill_bg = OP_BLUE_BG; pill_bd = OP_PURPLE; pill_tc = OP_WHITE;
            } else if (gp->patches.count > 0) {
                pill = "BROWSE";
                pill_bg = OP_CYAN_BG; pill_bd = OP_CYAN; pill_tc = OP_SELTXT;
            } else {
                pill = "IPS/BPS";
                pill_bg = OP_AMBER_BG; pill_bd = OP_LINE; pill_tc = OP_GOLD;
            }
        } else if (act == GAME_ACT_PLAY_ONLINE) {
            strcpy(label, "PLAY ONLINE");
            if (gp->core == ARCADE || gp->core == ARCADE_TATE) {
                desc = tate ? "TATE NETPLAY" : "HOST / JOIN ARCADE ROOMS";
            } else {
                desc = tate ? (gp->core == GENESIS ? "GENPLUS-GX NETPLAY"
                                                   : (gp->core == SNES ? "SNES9XGX NETPLAY" : "FCEUGX NETPLAY"))
                            : "HOST CLASSIC/MOD \xc2\xb7 JOIN ROOMS";
            }
            pill = "NETPLAY";
            pill_bg = OP_GREEN_BG; pill_bd = OP_GREEN; pill_tc = OP_GREEN_HI;
        } else {
            strcpy(label, "BACK");
            desc = "RETURN TO LIBRARY";
        }

        /* Crisp selection arrow or bullet */
        if (sel) {
            c_draw_tri_right(c, mx + 17, ry + (row_h - 6) / 2, OP_GOLD_HI);
        }

        int tx = mx + (sel ? 25 : 18);
        c_text8(c, tx, ry + (tate ? 4 : 4), label, sel ? OP_SELTXT : OP_TEXT, true, tate ? 12 : 18);
        c_narrow_clipped(c, tx, ry + (tate ? 15 : 14), desc,
                         sel ? OP_GOLD_HI : OP_DIM, false, mw - (pill ? 92 : 42));

        if (pill) {
            int pw = c_narrow_width(pill) + 10;
            if (pw < 38) pw = 38;
            c_micro_badge(c, mx + mw - pw - 16, ry + (row_h - 11) / 2, pw, 11,
                          pill, pill_bg, pill_bd, pill_tc);
        }

        ry += row_h + gap;
    }

    /* Footer */
    c_hline(c, mx + 10, my + mh - 18, mw - 20, OP_SUBLINE);
    c_narrow_center(c, mx, mw, my + mh - 12,
                    tate ? "A: SELECT   B: BACK" : "UP/DN: MOVE    A: SELECT    B: BACK",
                    OP_GOLD, false);
}

static void draw_game_mods_view(const game_popup_t *gp, online_canvas_t *c)
{
    const bool tate = c->rot90;
    const int mx = tate ? 18 : 20;
    const int mw = tate ? 202 : 280;
    const int mh = tate ? 256 : 198;
    const int my = tate ? 32 : 20;

    const char *slug = online_patch_system_slug(gp->core);
    if (!slug) slug = "nes";

    c_bevel_box(c, mx, my, mw, mh, OP_CARD_HI, OP_CARD_LO,
                OP_GOLD, OP_GOLD_HI, OP_LINE_LO, true, 2);

    /* Header */
    c_vgrad(c, mx + 2, my + 2, mw - 4, 20, OP_BAND_HI, OP_BAND_LO);
    c_hline(c, mx + 2, my + 22, mw - 4, OP_LINE);

    char hdr[64], cnt_b[24];
    if (gp->browse_all) {
        snprintf(hdr, sizeof hdr, "ALL %s PATCHES", gp->system_tag);
        snprintf(cnt_b, sizeof cnt_b, "%d TOTAL", gp->patches.count);
    } else {
        snprintf(hdr, sizeof hdr, "MODS: %.22s", gp->game_title);
        snprintf(cnt_b, sizeof cnt_b, "%d MATCH", gp->matched_count);
    }
    int bw = c_narrow_width(cnt_b) + 10;
    if (bw < 44) bw = 44;
    int max_hdr_chars = (mw - bw - 22) / 8;
    if (max_hdr_chars < 8) max_hdr_chars = 8;
    c_text8(c, mx + 10, my + 8, hdr, OP_GOLD, true, max_hdr_chars);
    c_micro_badge(c, mx + mw - bw - 8, my + 6, bw, 11, cnt_b,
                  gp->browse_all ? OP_CYAN_BG : OP_BLUE_BG,
                  gp->browse_all ? OP_CYAN : OP_PURPLE,
                  OP_WHITE);

    /* Subtitle bar */
    char sub[80];
    if (gp->browse_all) {
        snprintf(sub, sizeof sub, "SD:/PATCHES/%s/ \xc2\xb7 ALL VALID .IPS/.BPS", slug);
    } else {
        snprintf(sub, sizeof sub, "SD:/PATCHES/%s/ \xc2\xb7 SOFT-PATCH IN RAM", slug);
    }
    c_narrow_clipped(c, mx + 10, my + 26, sub, OP_DIM, false, mw - 20);
    c_hline(c, mx + 8, my + 36, mw - 16, OP_SUBLINE);

    int total_rows = game_popup_mods_row_count(gp);
    int vis = 4;
    const int row_h = tate ? 32 : 25;
    const int gap = 3;
    int ry = my + 40;

    if (!gp->browse_all && gp->matched_count == 0) {
        /* Empty matched explanation + Browse All row */
        c_bevel_box(c, mx + 8, ry, mw - 16, tate ? 86 : 68, OP_CARD, OP_MODAL,
                    OP_SUBLINE, OP_BAND_HI, OP_SHADOW, false, 1);
        c_narrow_center(c, mx, mw, ry + 10, "NO MATCHING PATCHES FOR THIS GAME", OP_GOLD_HI, true);
        char ex1[64];
        snprintf(ex1, sizeof ex1, "SD:/PATCHES/%s/<GAME>/*.IPS|BPS", slug);
        c_narrow_center(c, mx, mw, ry + 25, ex1, OP_TEXT, false);
        c_narrow_center(c, mx, mw, ry + 38, "OR <GAME> [MOD].IPS|BPS", OP_TEXT, false);
        c_narrow_center(c, mx, mw, ry + 52, "ZERO BUNDLED HACKS \xc2\xb7 STOCK ROMS SAFE", OP_GREEN_HI, false);

        int by = ry + (tate ? 94 : 74);
        bool sel = (gp->mod_sel == 0);
        c_bevel_box(c, mx + 8, by, mw - 16, row_h,
                    sel ? OP_SEL_HI : OP_BAND, sel ? OP_SEL_LO : OP_CARD_LO,
                    sel ? OP_GOLD : OP_SUBLINE, sel ? OP_GOLD_HI : OP_BAND_HI, OP_MODAL, false, 1);
        if (sel) c_fill(c, mx + 9, by + 1, 2, row_h - 2, OP_GOLD_HI);
        char ball[40];
        snprintf(ball, sizeof ball, "BROWSE ALL PATCHES (%d)", gp->patches.count);
        c_text8(c, mx + 15, by + 4, ball, sel ? OP_SELTXT : OP_TEXT, true, tate ? 16 : 24);
        c_narrow_clipped(c, mx + 15, by + 14,
                         "SHOW EVERY .IPS/.BPS IN SYSTEM FOLDER",
                         sel ? OP_GOLD_HI : OP_DIM, false, mw - 66);
        c_micro_badge(c, mx + mw - 48, by + (row_h - 11) / 2, 34, 11, "ALL",
                      OP_CYAN_BG, OP_CYAN, OP_WHITE);
    } else if (gp->browse_all && gp->patches.count == 0) {
        c_bevel_box(c, mx + 8, ry, mw - 16, 68, OP_CARD, OP_MODAL,
                    OP_SUBLINE, OP_BAND_HI, OP_SHADOW, false, 1);
        c_narrow_center(c, mx, mw, ry + 14, "NO PATCHES FOUND IN SYSTEM FOLDER", OP_GOLD_HI, true);
        char ex[64];
        snprintf(ex, sizeof ex, "DROP .IPS OR .BPS INTO SD:/PATCHES/%s/", slug);
        c_narrow_center(c, mx, mw, ry + 30, ex, OP_TEXT, false);
        c_narrow_center(c, mx, mw, ry + 46, "MAX 4 MB \xc2\xb7 STOCK ROMS NEVER MODIFIED", OP_GREEN_HI, false);

        int by = ry + 74;
        c_bevel_box(c, mx + 8, by, mw - 16, row_h, OP_SEL_HI, OP_SEL_LO,
                    OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
        c_fill(c, mx + 9, by + 1, 2, row_h - 2, OP_GOLD_HI);
        c_text8(c, mx + 15, by + 8, "BACK TO MATCHED MODS", OP_SELTXT, true, tate ? 18 : 24);
    } else {
        for (int row = 0; row < vis && (gp->mod_top + row) < total_rows; row++) {
            int ridx = gp->mod_top + row;
            bool sel = (ridx == gp->mod_sel);
            if (sel) {
                c_bevel_box(c, mx + 8, ry, mw - 16, row_h, OP_SEL_HI, OP_SEL_LO,
                            OP_GOLD, OP_GOLD_HI, OP_SEL_LO, false, 1);
                c_fill(c, mx + 9, ry + 1, 2, row_h - 2, OP_GOLD_HI);
            } else {
                c_bevel_box(c, mx + 8, ry, mw - 16, row_h, OP_BAND, OP_CARD_LO,
                            OP_SUBLINE, OP_BAND_HI, OP_MODAL, false, 1);
            }

            bool is_footer_row = (!gp->browse_all && ridx == gp->matched_count) ||
                                 (gp->browse_all && ridx == gp->patches.count);

            if (is_footer_row) {
                if (!gp->browse_all) {
                    char ball[40];
                    snprintf(ball, sizeof ball, "BROWSE ALL PATCHES (%d)", gp->patches.count);
                    c_text8(c, mx + 15, ry + 4, ball, sel ? OP_SELTXT : OP_CYAN, true, tate ? 16 : 24);
                    c_narrow_clipped(c, mx + 15, ry + 14,
                                     "SHOW EVERY .IPS/.BPS IN SYSTEM FOLDER",
                                     sel ? OP_GOLD_HI : OP_DIM, false, mw - 66);
                    c_micro_badge(c, mx + mw - 48, ry + (row_h - 11) / 2, 34, 11, "ALL",
                                  OP_CYAN_BG, OP_CYAN, OP_WHITE);
                } else {
                    c_text8(c, mx + 15, ry + 4, "BACK TO MATCHED MODS",
                            sel ? OP_SELTXT : OP_GOLD, true, tate ? 18 : 24);
                    c_narrow_clipped(c, mx + 15, ry + 14,
                                     "FILTER TO THIS GAME ONLY",
                                     sel ? OP_GOLD_HI : OP_DIM, false, mw - 42);
                }
            } else {
                int pidx = gp->browse_all ? ridx : gp->matched_idx[ridx];
                const online_patch_entry_t *pe = &gp->patches.items[pidx];
                char mname[64] = {0};
                online_patch_match_kind_t mk = online_patch_match_game(
                    pe, gp->game_title, gp->rom_path, mname, sizeof mname);
                const char *title_s = (mk != ONLINE_PATCH_MATCH_NONE && mname[0])
                                      ? mname : pe->display_name;

                char kbs[20], meta[80];
                format_patch_kb(pe->size, kbs, sizeof kbs);
                if (gp->browse_all && pe->game_folder[0]) {
                    snprintf(meta, sizeof meta, "%.16s \xc2\xb7 %s \xc2\xb7 %.8s",
                             pe->game_folder, kbs, pe->sha256);
                } else {
                    const char *src_tag = (mk == ONLINE_PATCH_MATCH_FOLDER) ? "FOLDER" :
                                          (mk == ONLINE_PATCH_MATCH_PREFIX) ? "PREFIX" :
                                          (mk == ONLINE_PATCH_MATCH_EXACT)  ? "EXACT"  : "ALL";
                    snprintf(meta, sizeof meta, "%s \xc2\xb7 %s \xc2\xb7 SHA:%.8s",
                             src_tag, kbs, pe->sha256);
                }

                c_text8(c, mx + 15, ry + 4, title_s, sel ? OP_SELTXT : OP_TEXT, true,
                        tate ? 12 : 20);
                c_narrow_clipped(c, mx + 15, ry + 14, meta,
                                 sel ? OP_GOLD_HI : OP_DIM, false, mw - 94);

                bool is_bps = (pe->format == ONLINE_PATCH_FMT_BPS);
                c_micro_badge(c, mx + mw - 84, ry + (row_h - 11) / 2, 26, 11,
                              is_bps ? "BPS" : "IPS", OP_BLUE_BG, OP_PURPLE, OP_WHITE);
                if (mk != ONLINE_PATCH_MATCH_NONE) {
                    c_micro_badge(c, mx + mw - 54, ry + (row_h - 11) / 2, 40, 11,
                                  "VALID", OP_GREEN_BG, OP_GREEN, OP_GREEN_HI);
                } else {
                    c_micro_badge(c, mx + mw - 54, ry + (row_h - 11) / 2, 40, 11,
                                  "PATCH", OP_AMBER_BG, OP_LINE, OP_GOLD);
                }
            }
            ry += row_h + gap;
        }
    }

    /* Selected file info strip */
    c_hline(c, mx + 8, my + mh - 36, mw - 16, OP_SUBLINE);
    char mlabel[64];
    const online_patch_entry_t *sel_pe = game_popup_selected_patch(gp, mlabel, sizeof mlabel);
    if (sel_pe) {
        char pinfo[96];
        if (sel_pe->game_folder[0])
            snprintf(pinfo, sizeof pinfo, "FILE: %.20s/%.24s",
                     sel_pe->game_folder, sel_pe->filename);
        else
            snprintf(pinfo, sizeof pinfo, "FILE: %.42s", sel_pe->filename);
        c_narrow_clipped(c, mx + 12, my + mh - 31, pinfo, OP_CYAN, false, mw - 24);
    } else {
        c_narrow_center(c, mx, mw, my + mh - 31,
                        gp->browse_all ? "PRESS A TO RETURN TO GAME MATCHES"
                                       : "PRESS A TO BROWSE EVERY PATCH IN FOLDER",
                        OP_DIM, false);
    }

    /* Footer hints */
    c_hline(c, mx + 10, my + mh - 18, mw - 20, OP_SUBLINE);
    const char *fhint = tate
        ? "A: PLAY MOD   B: BACK"
        : (gp->has_online && sel_pe && sel_pe->size <= ONLINE_PATCH_MAX_SIZE
            ? "A: PLAY MOD   +: HOST ONLINE   B: BACK"
            : "UP/DN: PICK   A: PLAY MOD   B: BACK");
    c_narrow_center(c, mx, mw, my + mh - 12, fhint, OP_GOLD, false);
}

void game_popup_draw(const game_popup_t *gp, online_canvas_t *c, bool dim_bg)
{
    if (!gp || !c) return;
    if (dim_bg) c_dim_backdrop(c);
    online_canvas_reset_bounds(c);
    if (gp->view == GAME_POPUP_VIEW_MODS)
        draw_game_mods_view(gp, c);
    else
        draw_game_action_view(gp, c);
}
