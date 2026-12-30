/*
 * Scanline Offline Game Action Popup & Per-Game Mods Picker (240p CRT UI).
 * Renders strictly within 16px CRT overscan safe borders in both Horizontal
 * (x:16..304, y:16..224) and TATE portrait (rotated 90 deg CCW into 320x240).
 */
#include "mod_ui.h"
#include "font8x8_basic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum {
	MP_BG = 0, MP_BAND, MP_BAND_HI, MP_BAND_LO,
	MP_LINE, MP_LINE_HI, MP_LINE_LO,
	MP_TEXT, MP_DIM,
	MP_GOLD, MP_GOLD_HI, MP_GOLD_LO,
	MP_SEL, MP_SEL_HI, MP_SEL_LO, MP_SELTXT,
	MP_SHADOW,
	MP_GREEN, MP_GREEN_HI, MP_GREEN_BG,
	MP_BLUE_BG, MP_PURPLE,
	MP_CYAN, MP_CYAN_BG,
	MP_WHITE,
	MP_CARD, MP_CARD_HI, MP_CARD_LO,
	MP_SUBLINE, MP_MODAL, MP_AMBER_BG,
	MP_COUNT
};

static const uint8_t MP_RGB[MP_COUNT][3] = {
	[MP_BG]       = {0x19, 0x17, 0x15},
	[MP_BAND]     = {0x30, 0x2c, 0x27},
	[MP_BAND_HI]  = {0x41, 0x3b, 0x34},
	[MP_BAND_LO]  = {0x23, 0x20, 0x1c},
	[MP_LINE]     = {0x88, 0x74, 0x5a},
	[MP_LINE_HI]  = {0xb0, 0x99, 0x78},
	[MP_LINE_LO]  = {0x52, 0x45, 0x35},
	[MP_TEXT]     = {0xed, 0xe5, 0xd6},
	[MP_DIM]      = {0xc5, 0xb9, 0xa5},
	[MP_GOLD]     = {0xf5, 0xc1, 0x7e},
	[MP_GOLD_HI]  = {0xff, 0xd9, 0xa0},
	[MP_GOLD_LO]  = {0xb8, 0x83, 0x43},
	[MP_SEL]      = {0x79, 0x54, 0x33},
	[MP_SEL_HI]   = {0x9a, 0x6d, 0x44},
	[MP_SEL_LO]   = {0x57, 0x3a, 0x21},
	[MP_SELTXT]   = {0xff, 0xff, 0xff},
	[MP_SHADOW]   = {0x00, 0x00, 0x00},
	[MP_GREEN]    = {0x58, 0xc8, 0x70},
	[MP_GREEN_HI] = {0x84, 0xe2, 0x98},
	[MP_GREEN_BG] = {0x1d, 0x45, 0x28},
	[MP_BLUE_BG]  = {0x1c, 0x2f, 0x4d},
	[MP_PURPLE]   = {0xb0, 0x88, 0xf0},
	[MP_CYAN]     = {0x68, 0xc4, 0xc8},
	[MP_CYAN_BG]  = {0x1a, 0x39, 0x3e},
	[MP_WHITE]    = {0xff, 0xff, 0xff},
	[MP_CARD]     = {0x21, 0x1e, 0x1b},
	[MP_CARD_HI]  = {0x28, 0x24, 0x20},
	[MP_CARD_LO]  = {0x1b, 0x18, 0x15},
	[MP_SUBLINE]  = {0x4d, 0x42, 0x35},
	[MP_MODAL]    = {0x14, 0x12, 0x10},
	[MP_AMBER_BG] = {0x46, 0x30, 0x16},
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

static inline uint32_t pcol(const mod_canvas_t *c, int id)
{
	return pack_pixel(c->rgb_mode, MP_RGB[id][0], MP_RGB[id][1], MP_RGB[id][2]);
}

void mod_canvas_reset_bounds(mod_canvas_t *c)
{
	c->min_x = MOD_W;
	c->min_y = MOD_H;
	c->max_x = 0;
	c->max_y = 0;
}

void mod_canvas_init(mod_canvas_t *c, uint32_t *fb, bool rgb_mode)
{
	c->fb = fb;
	c->rgb_mode = rgb_mode;
	c->rot90 = false;
	c->track_ui = true;
	mod_canvas_reset_bounds(c);
}

static inline void rec_ui(mod_canvas_t *c, int x, int y)
{
	if (!c->track_ui) return;
	if (x < c->min_x) c->min_x = x;
	if (y < c->min_y) c->min_y = y;
	if (x + 1 > c->max_x) c->max_x = x + 1;
	if (y + 1 > c->max_y) c->max_y = y + 1;
}

static inline void c_put_raw(mod_canvas_t *c, int x, int y, uint32_t px)
{
	if (c->rot90) {
		if ((unsigned)x < MOD_H && (unsigned)y < MOD_W) {
			int px_x = y;
			int px_y = (MOD_H - 1) - x;
			c->fb[px_y * MOD_W + px_x] = px;
			rec_ui(c, px_x, px_y);
		}
	} else {
		if ((unsigned)x < MOD_W && (unsigned)y < MOD_H) {
			c->fb[y * MOD_W + x] = px;
			rec_ui(c, x, y);
		}
	}
}

static void c_fill_raw(mod_canvas_t *c, int x, int y, int w, int h, uint32_t px)
{
	int cw = c->rot90 ? MOD_H : MOD_W;
	int ch = c->rot90 ? MOD_W : MOD_H;
	int x0 = x < 0 ? 0 : x;
	int y0 = y < 0 ? 0 : y;
	int x1 = x + w > cw ? cw : x + w;
	int y1 = y + h > ch ? ch : y + h;
	if (x1 <= x0 || y1 <= y0) return;
	if (c->rot90) {
		for (int xx = x0; xx < x1; xx++) {
			int px_y = (MOD_H - 1) - xx;
			uint32_t *row = c->fb + px_y * MOD_W + y0;
			for (int yy = 0; yy < y1 - y0; yy++) row[yy] = px;
		}
		if (c->track_ui) {
			rec_ui(c, y0, (MOD_H - 1) - (x1 - 1));
			rec_ui(c, y1 - 1, (MOD_H - 1) - x0);
		}
		return;
	}
	for (int yy = y0; yy < y1; yy++) {
		uint32_t *row = c->fb + yy * MOD_W + x0;
		for (int xx = 0; xx < x1 - x0; xx++) row[xx] = px;
	}
	if (c->track_ui) {
		rec_ui(c, x0, y0);
		rec_ui(c, x1 - 1, y1 - 1);
	}
}

static void c_fill(mod_canvas_t *c, int x, int y, int w, int h, int col)
{
	c_fill_raw(c, x, y, w, h, pcol(c, col));
}

static void c_fill_rgb(mod_canvas_t *c, int x, int y, int w, int h, int r, int g, int b)
{
	c_fill_raw(c, x, y, w, h, pack_pixel(c->rgb_mode, r, g, b));
}

static void c_vgrad(mod_canvas_t *c, int x, int y, int w, int h, int c_top, int c_bot)
{
	if (w <= 0 || h <= 0) return;
	int r0 = MP_RGB[c_top][0], g0 = MP_RGB[c_top][1], b0 = MP_RGB[c_top][2];
	int r1 = MP_RGB[c_bot][0], g1 = MP_RGB[c_bot][1], b1 = MP_RGB[c_bot][2];
	int denom = h > 1 ? h - 1 : 1;
	for (int j = 0; j < h; j++) {
		int r = r0 + ((r1 - r0) * j) / denom;
		int g = g0 + ((g1 - g0) * j) / denom;
		int b = b0 + ((b1 - b0) * j) / denom;
		c_fill_raw(c, x, y + j, w, 1, pack_pixel(c->rgb_mode, r, g, b));
	}
}

static inline void c_hline(mod_canvas_t *c, int x, int y, int w, int col)
{
	c_fill(c, x, y, w, 1, col);
}

static inline void c_vline(mod_canvas_t *c, int x, int y, int h, int col)
{
	c_fill(c, x, y, 1, h, col);
}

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

static void c_glyph8(mod_canvas_t *c, int x, int y, unsigned char ch, int col)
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

static int c_text8(mod_canvas_t *c, int x, int y, const char *s, int col, bool shadow, int max_chars)
{
	int n = 0;
	for (; s && *s && (max_chars < 0 || n < max_chars); s++, n++) {
		unsigned char ch = (unsigned char)toupper((unsigned char)*s);
		if (shadow) c_glyph8(c, x + n * 8 + 1, y + 1, ch, MP_SHADOW);
		c_glyph8(c, x + n * 8, y, ch, col);
	}
	return n * 8;
}

static int c_narrow_step(unsigned char ch)
{
	ch = (unsigned char)toupper(ch);
	if (ch == ' ') return 4;
	if (ch == '.' || ch == ',' || ch == ':' || ch == '!' || ch == 0xb7 || ch == '|') return 3;
	if (ch == '[' || ch == ']') return 4;
	if (ch == '-' || ch == '=' || ch == '/' || ch == '<' || ch == '>' || ch == '(' || ch == ')') return 5;
	return 6;
}

static int c_narrow_width(const char *s)
{
	int w = 0;
	for (; s && *s; s++) {
		unsigned char ch = (unsigned char)*s;
		if (ch == 0xc2 && (unsigned char)s[1] == 0xb7) {
			w += 3;
			s++;
			continue;
		}
		w += c_narrow_step(ch);
	}
	return w > 0 ? w - 1 : 0;
}

static void c_narrow_raw(mod_canvas_t *c, int x, int y, const char *s, int col, int max_w)
{
	static const uint8_t g_hash[5] = {20,62,20,62,20};
	static const uint8_t g_dash[4] = {8,8,8,8};
	static const uint8_t g_eq[4]   = {20,20,20,20};
	static const uint8_t g_sl[4]   = {64,48,12,3};
	static const uint8_t g_pl[5]   = {8,8,62,8,8};
	static const uint8_t g_amp[5]  = {54,73,85,34,80};
	static const uint8_t g_gt[4]   = {65,34,20,8};
	static const uint8_t g_lt[4]   = {8,20,34,65};
	static const uint8_t g_lp[4]   = {0,28,34,65};
	static const uint8_t g_rp[4]   = {65,34,28,0};
	static const uint8_t g_lb[3]   = {127,65,65};
	static const uint8_t g_rb[3]   = {65,65,127};
	static const uint8_t g_und[5]  = {64,64,64,64,64};
	static const uint8_t g_q[5]    = {2,1,89,9,6};
	static const uint8_t g_pct[5]  = {35,19,8,100,98};
	static const uint8_t g_pipe[1] = {127};

	int start_x = x;
	uint32_t px = pcol(c, col);
	for (; s && *s; s++) {
		unsigned char ch = (unsigned char)*s;
		if (ch == 0xc2 && (unsigned char)s[1] == 0xb7) {
			ch = 0xb7;
			s++;
		} else {
			ch = (unsigned char)toupper(ch);
		}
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
	}
}

static void c_narrow(mod_canvas_t *c, int x, int y, const char *s, int col, bool shadow)
{
	if (shadow) c_narrow_raw(c, x + 1, y + 1, s, MP_SHADOW, 0);
	c_narrow_raw(c, x, y, s, col, 0);
}

static void c_narrow_clipped(mod_canvas_t *c, int x, int y, const char *s, int col, bool shadow, int max_w)
{
	if (shadow) c_narrow_raw(c, x + 1, y + 1, s, MP_SHADOW, max_w);
	c_narrow_raw(c, x, y, s, col, max_w);
}

static void c_narrow_center(mod_canvas_t *c, int x0, int w, int y, const char *s, int col, bool shadow)
{
	int tw = c_narrow_width(s);
	c_narrow(c, x0 + (w - tw) / 2, y, s, col, shadow);
}

static void c_bevel_box(mod_canvas_t *c, int x, int y, int w, int h,
                        int fill_top, int fill_bot, int border, int hi, int lo,
                        bool shadow, int border_w)
{
	if (shadow) c_fill(c, x + 2, y + 2, w, h, MP_SHADOW);
	c_fill(c, x, y, w, h, border);
	c_hline(c, x, y, w - 1, hi);
	c_vline(c, x, y, h - 1, hi);
	c_hline(c, x + 1, y + h - 1, w - 1, lo);
	c_vline(c, x + w - 1, y + 1, h - 1, lo);
	int iw = w - 2 * border_w, ih = h - 2 * border_w;
	if (iw > 0 && ih > 0)
		c_vgrad(c, x + border_w, y + border_w, iw, ih, fill_top, fill_bot);
}

static void c_micro_badge(mod_canvas_t *c, int x, int y, int w, int h,
                          const char *label, int bg, int border, int text_c)
{
	c_fill(c, x + 1, y, w - 2, h, border);
	c_fill(c, x, y + 1, w, h - 2, border);
	c_fill(c, x + 1, y + 1, w - 2, h - 2, bg);
	int r = (MP_RGB[bg][0] * 3 + MP_RGB[border][0]) / 4;
	int g = (MP_RGB[bg][1] * 3 + MP_RGB[border][1]) / 4;
	int b = (MP_RGB[bg][2] * 3 + MP_RGB[border][2]) / 4;
	c_fill_rgb(c, x + 1, y + 1, w - 2, 1, r, g, b);
	c_narrow_center(c, x, w, y + (h - 7) / 2, label, text_c, false);
}

static void c_draw_tri_right(mod_canvas_t *c, int x, int y, int col)
{
	c_fill(c, x,     y,     1, 5, col);
	c_fill(c, x + 1, y + 1, 1, 3, col);
	c_fill(c, x + 2, y + 2, 1, 1, col);
}

static void c_dim_backdrop(mod_canvas_t *c)
{
	for (int i = 0; i < MOD_W * MOD_H; i++) {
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
			cb = 128 + ((cb - 128) * 5) / 16;
			cr = 128 + ((cr - 128) * 5) / 16;
			c->fb[i] = ((uint32_t)y0 << 24) | ((uint32_t)cb << 16) | ((uint32_t)y1 << 8) | (uint32_t)cr;
		}
	}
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

/* --------------------- Game Action Popup & Mods Picker --------------------- */

static void game_popup_rebuild_actions(game_popup_t *gp)
{
	gp->action_count = 0;
	gp->actions[gp->action_count++] = GAME_ACT_PLAY;
	if (gp->has_mods)
		gp->actions[gp->action_count++] = GAME_ACT_MODS;
	gp->actions[gp->action_count++] = GAME_ACT_BACK;
	if (gp->action_sel >= gp->action_count) gp->action_sel = 0;
}

void game_popup_refresh_matches(game_popup_t *gp)
{
	if (!gp) return;
	gp->matched_count = mod_patch_filter_for_game(
		&gp->patches, gp->game_title, gp->rom_path,
		gp->matched_idx, MOD_MAX_PATCHES);
	if (gp->mod_sel > gp->matched_count) gp->mod_sel = 0;
	gp->mod_top = 0;
}

bool game_popup_should_open_on_a(const game_popup_t *gp)
{
	return gp && gp->matched_count > 0;
}

bool game_popup_should_open_on_a_for_rom(enum core core, const char *game_title,
                                         const char *rom_path, bool scan_sd)
{
	if (!scan_sd || !mod_patch_system_slug(core)) return false;
	return mod_patch_find_for_rom(core, game_title, rom_path, NULL, NULL, 0) > 0;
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

	gp->has_mods = (mod_patch_system_slug(core) != NULL);
	gp->view = GAME_POPUP_VIEW_ACTIONS;
	gp->result = GAME_POPUP_RES_OPEN;

	mod_patch_index_init(&gp->patches);
	if (scan_sd && gp->has_mods) {
		gp->matched_count = mod_patch_find_for_rom(
			core, gp->game_title, gp->rom_path,
			&gp->patches, gp->matched_idx, MOD_MAX_PATCHES);
		if (gp->matched_count > MOD_MAX_PATCHES)
			gp->matched_count = MOD_MAX_PATCHES;
	}
	game_popup_rebuild_actions(gp);
}

void game_popup_free(game_popup_t *gp)
{
	if (!gp) return;
	mod_patch_index_free(&gp->patches);
	gp->matched_count = 0;
}

static int game_popup_mods_row_count(const game_popup_t *gp)
{
	if (gp->browse_all)
		return gp->patches.count + 1;
	return gp->matched_count + 1;
}

static const mod_patch_entry_t *game_popup_selected_patch(const game_popup_t *gp,
                                                          char *mod_label_out,
                                                          size_t mod_label_cap)
{
	if (mod_label_out && mod_label_cap) mod_label_out[0] = 0;
	if (gp->browse_all) {
		if (gp->mod_sel >= 0 && gp->mod_sel < gp->patches.count) {
			const mod_patch_entry_t *pe = &gp->patches.items[gp->mod_sel];
			char mname[64];
			if (mod_patch_match_game(pe, gp->game_title, gp->rom_path,
			                         mname, sizeof mname) != MOD_PATCH_MATCH_NONE && mname[0]) {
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
			const mod_patch_entry_t *pe = &gp->patches.items[idx];
			if (mod_label_out && mod_label_cap) {
				mod_patch_match_game(pe, gp->game_title, gp->rom_path,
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
		if (keys & MP_B) {
			gp->result = GAME_POPUP_RES_BACK;
			return;
		}
		if ((keys & MP_UP) && gp->action_count > 0) {
			gp->action_sel = (gp->action_sel + gp->action_count - 1) % gp->action_count;
			return;
		}
		if ((keys & MP_DOWN) && gp->action_count > 0) {
			gp->action_sel = (gp->action_sel + 1) % gp->action_count;
			return;
		}
		if (keys & MP_A) {
			game_action_id_t act = gp->actions[gp->action_sel];
			if (act == GAME_ACT_PLAY) {
				gp->result = GAME_POPUP_RES_PLAY_CLEAN;
			} else if (act == GAME_ACT_MODS) {
				gp->view = GAME_POPUP_VIEW_MODS;
				gp->browse_all = false;
				gp->mod_sel = 0;
				gp->mod_top = 0;
			} else {
				gp->result = GAME_POPUP_RES_BACK;
			}
		}
		return;
	}

	/* GAME_POPUP_VIEW_MODS */
	int total = game_popup_mods_row_count(gp);
	int vis = 4;

	if (keys & MP_B) {
		if (gp->browse_all) {
			gp->browse_all = false;
			gp->mod_sel = 0;
			gp->mod_top = 0;
		} else {
			gp->view = GAME_POPUP_VIEW_ACTIONS;
		}
		return;
	}
	if ((keys & MP_UP) && total > 0) {
		gp->mod_sel = (gp->mod_sel + total - 1) % total;
	} else if ((keys & MP_DOWN) && total > 0) {
		gp->mod_sel = (gp->mod_sel + 1) % total;
	} else if (keys & MP_A) {
		char mlabel[64];
		const mod_patch_entry_t *pe = game_popup_selected_patch(gp, mlabel, sizeof mlabel);
		if (pe) {
			snprintf(gp->chosen_patch_path, sizeof gp->chosen_patch_path, "%s", pe->path);
			snprintf(gp->chosen_mod_label, sizeof gp->chosen_mod_label, "%s", mlabel);
			gp->result = GAME_POPUP_RES_PLAY_MOD;
			return;
		}
		gp->browse_all = !gp->browse_all;
		gp->mod_sel = 0;
		gp->mod_top = 0;
		return;
	}

	if (gp->mod_sel < gp->mod_top) gp->mod_top = gp->mod_sel;
	if (gp->mod_sel >= gp->mod_top + vis) gp->mod_top = gp->mod_sel - vis + 1;
}

static void draw_game_action_view(const game_popup_t *gp, mod_canvas_t *c)
{
	const bool tate = c->rot90;
	const int mx = tate ? 20 : 30;
	const int mw = tate ? 200 : 260;
	const int mh = tate ? 188 : 176;
	const int my = tate ? 66 : 32;

	c_bevel_box(c, mx, my, mw, mh, MP_CARD_HI, MP_CARD_LO,
	            MP_GOLD, MP_GOLD_HI, MP_LINE_LO, true, 2);

	/* Header bar */
	c_vgrad(c, mx + 2, my + 2, mw - 4, 22, MP_BAND_HI, MP_BAND_LO);
	c_hline(c, mx + 2, my + 24, mw - 4, MP_LINE);

	int badge_w = c_narrow_width(gp->system_tag) + 12;
	if (badge_w < 28) badge_w = 28;
	int max_title_chars = (mw - badge_w - 22) / 8;
	if (max_title_chars < 8) max_title_chars = 8;
	c_text8(c, mx + 10, my + 9, gp->game_title, MP_GOLD, true, max_title_chars);
	c_micro_badge(c, mx + mw - badge_w - 8, my + 7, badge_w, 11,
	              gp->system_tag, MP_AMBER_BG, MP_GOLD, MP_GOLD_HI);

	/* Metadata subtitle strip */
	char sub[80];
	if (gp->has_mods) {
		const char *slug = mod_patch_system_slug(gp->core);
		snprintf(sub, sizeof sub, "CLEAN ROM \xc2\xb7 SD:/PATCHES/%s", slug ? slug : "ROM");
	} else {
		snprintf(sub, sizeof sub, "%s", gp->detail[0] ? gp->detail : "OFFICIAL LAUNCH \xc2\xb7 240P");
	}
	c_narrow_clipped(c, mx + 10, my + 29, sub, MP_DIM, false, mw - 20);
	c_hline(c, mx + 8, my + 39, mw - 16, MP_SUBLINE);

	/* Action rows */
	const int row_h = tate ? 26 : 24;
	const int gap = 4;
	int total_h = gp->action_count * row_h + (gp->action_count - 1) * gap;
	int avail_y0 = my + 43;
	int avail_h = (my + mh - 22) - avail_y0;
	int ry = avail_y0 + (avail_h > total_h ? (avail_h - total_h) / 2 : 0);

	for (int i = 0; i < gp->action_count; i++) {
		game_action_id_t act = gp->actions[i];
		bool sel = (i == gp->action_sel);
		if (sel) {
			c_bevel_box(c, mx + 10, ry, mw - 20, row_h, MP_SEL_HI, MP_SEL_LO,
			            MP_GOLD, MP_GOLD_HI, MP_SEL_LO, false, 1);
			c_fill(c, mx + 11, ry + 1, 2, row_h - 2, MP_GOLD_HI);
		} else {
			c_bevel_box(c, mx + 10, ry, mw - 20, row_h, MP_BAND, MP_CARD_LO,
			            MP_SUBLINE, MP_BAND_HI, MP_MODAL, false, 1);
		}

		char label[36];
		const char *desc = "";
		const char *pill = NULL;
		int pill_bg = MP_AMBER_BG, pill_bd = MP_LINE, pill_tc = MP_GOLD;

		if (act == GAME_ACT_PLAY) {
			strcpy(label, "PLAY");
			desc = tate ? "OFFICIAL ROM" : "LAUNCH CLEAN OFFICIAL ROM";
			pill = "OFFLINE";
			pill_bg = MP_GREEN_BG; pill_bd = MP_GREEN; pill_tc = MP_GREEN_HI;
		} else if (act == GAME_ACT_MODS) {
			if (gp->matched_count > 0)
				snprintf(label, sizeof label, "MODS (%d)", gp->matched_count);
			else
				strcpy(label, "MODS");
			desc = tate ? "IPS/BPS PATCHES" : "SOFT-PATCH IN RAM \xc2\xb7 ROM SAFE";
			if (gp->matched_count > 0) {
				pill = "READY";
				pill_bg = MP_BLUE_BG; pill_bd = MP_PURPLE; pill_tc = MP_WHITE;
			} else if (gp->patches.count > 0) {
				pill = "BROWSE";
				pill_bg = MP_CYAN_BG; pill_bd = MP_CYAN; pill_tc = MP_SELTXT;
			} else {
				pill = "IPS/BPS";
				pill_bg = MP_AMBER_BG; pill_bd = MP_LINE; pill_tc = MP_GOLD;
			}
		} else {
			strcpy(label, "BACK");
			desc = "RETURN TO LIBRARY";
		}

		if (sel)
			c_draw_tri_right(c, mx + 17, ry + (row_h - 6) / 2, MP_GOLD_HI);

		int tx = mx + (sel ? 25 : 18);
		c_text8(c, tx, ry + 4, label, sel ? MP_SELTXT : MP_TEXT, true, tate ? 12 : 18);
		c_narrow_clipped(c, tx, ry + (tate ? 15 : 14), desc,
		                 sel ? MP_GOLD_HI : MP_DIM, false, mw - (pill ? 92 : 42));

		if (pill) {
			int pw = c_narrow_width(pill) + 10;
			if (pw < 38) pw = 38;
			c_micro_badge(c, mx + mw - pw - 16, ry + (row_h - 11) / 2, pw, 11,
			              pill, pill_bg, pill_bd, pill_tc);
		}

		ry += row_h + gap;
	}

	/* Footer */
	c_hline(c, mx + 10, my + mh - 18, mw - 20, MP_SUBLINE);
	c_narrow_center(c, mx, mw, my + mh - 12,
	                tate ? "A: SELECT   B: BACK" : "UP/DN: MOVE    A: SELECT    B: BACK",
	                MP_GOLD, false);
}

static void draw_game_mods_view(const game_popup_t *gp, mod_canvas_t *c)
{
	const bool tate = c->rot90;
	const int mx = tate ? 18 : 20;
	const int mw = tate ? 202 : 280;
	const int mh = tate ? 256 : 198;
	const int my = tate ? 32 : 20;

	const char *slug = mod_patch_system_slug(gp->core);
	if (!slug) slug = "nes";

	c_bevel_box(c, mx, my, mw, mh, MP_CARD_HI, MP_CARD_LO,
	            MP_GOLD, MP_GOLD_HI, MP_LINE_LO, true, 2);

	/* Header */
	c_vgrad(c, mx + 2, my + 2, mw - 4, 20, MP_BAND_HI, MP_BAND_LO);
	c_hline(c, mx + 2, my + 22, mw - 4, MP_LINE);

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
	c_text8(c, mx + 10, my + 8, hdr, MP_GOLD, true, max_hdr_chars);
	c_micro_badge(c, mx + mw - bw - 8, my + 6, bw, 11, cnt_b,
	              gp->browse_all ? MP_CYAN_BG : MP_BLUE_BG,
	              gp->browse_all ? MP_CYAN : MP_PURPLE,
	              MP_WHITE);

	/* Subtitle bar */
	char sub[80];
	if (gp->browse_all)
		snprintf(sub, sizeof sub, "SD:/PATCHES/%s/ \xc2\xb7 ALL VALID .IPS/.BPS", slug);
	else
		snprintf(sub, sizeof sub, "SD:/PATCHES/%s/ \xc2\xb7 SOFT-PATCH IN RAM", slug);
	c_narrow_clipped(c, mx + 10, my + 26, sub, MP_DIM, false, mw - 20);
	c_hline(c, mx + 8, my + 36, mw - 16, MP_SUBLINE);

	int total_rows = game_popup_mods_row_count(gp);
	int vis = 4;
	const int row_h = tate ? 32 : 25;
	const int gap = 3;
	int ry = my + 40;

	if (!gp->browse_all && gp->matched_count == 0) {
		c_bevel_box(c, mx + 8, ry, mw - 16, tate ? 86 : 68, MP_CARD, MP_MODAL,
		            MP_SUBLINE, MP_BAND_HI, MP_SHADOW, false, 1);
		c_narrow_center(c, mx, mw, ry + 10, "NO MATCHING PATCHES FOR THIS GAME", MP_GOLD_HI, true);
		char ex1[64];
		snprintf(ex1, sizeof ex1, "SD:/PATCHES/%s/<GAME>/*.IPS|BPS", slug);
		c_narrow_center(c, mx, mw, ry + 25, ex1, MP_TEXT, false);
		c_narrow_center(c, mx, mw, ry + 38, "OR <GAME> [MOD].IPS|BPS", MP_TEXT, false);
		c_narrow_center(c, mx, mw, ry + 52, "ZERO BUNDLED HACKS \xc2\xb7 STOCK ROMS SAFE", MP_GREEN_HI, false);

		int by = ry + (tate ? 94 : 74);
		bool sel = (gp->mod_sel == 0);
		c_bevel_box(c, mx + 8, by, mw - 16, row_h,
		            sel ? MP_SEL_HI : MP_BAND, sel ? MP_SEL_LO : MP_CARD_LO,
		            sel ? MP_GOLD : MP_SUBLINE, sel ? MP_GOLD_HI : MP_BAND_HI, MP_MODAL, false, 1);
		if (sel) c_fill(c, mx + 9, by + 1, 2, row_h - 2, MP_GOLD_HI);
		char ball[40];
		snprintf(ball, sizeof ball, "BROWSE ALL PATCHES (%d)", gp->patches.count);
		c_text8(c, mx + 15, by + 4, ball, sel ? MP_SELTXT : MP_TEXT, true, tate ? 16 : 24);
		c_narrow_clipped(c, mx + 15, by + 14,
		                 "SHOW EVERY .IPS/.BPS IN SYSTEM FOLDER",
		                 sel ? MP_GOLD_HI : MP_DIM, false, mw - 66);
		c_micro_badge(c, mx + mw - 48, by + (row_h - 11) / 2, 34, 11, "ALL",
		              MP_CYAN_BG, MP_CYAN, MP_WHITE);
	} else if (gp->browse_all && gp->patches.count == 0) {
		c_bevel_box(c, mx + 8, ry, mw - 16, 68, MP_CARD, MP_MODAL,
		            MP_SUBLINE, MP_BAND_HI, MP_SHADOW, false, 1);
		c_narrow_center(c, mx, mw, ry + 14, "NO PATCHES FOUND IN SYSTEM FOLDER", MP_GOLD_HI, true);
		char ex[64];
		snprintf(ex, sizeof ex, "DROP .IPS OR .BPS INTO SD:/PATCHES/%s/", slug);
		c_narrow_center(c, mx, mw, ry + 30, ex, MP_TEXT, false);
		c_narrow_center(c, mx, mw, ry + 46, "MAX 4 MB \xc2\xb7 STOCK ROMS NEVER MODIFIED", MP_GREEN_HI, false);

		int by = ry + 74;
		c_bevel_box(c, mx + 8, by, mw - 16, row_h, MP_SEL_HI, MP_SEL_LO,
		            MP_GOLD, MP_GOLD_HI, MP_SEL_LO, false, 1);
		c_fill(c, mx + 9, by + 1, 2, row_h - 2, MP_GOLD_HI);
		c_text8(c, mx + 15, by + 8, "BACK TO MATCHED MODS", MP_SELTXT, true, tate ? 18 : 24);
	} else {
		for (int row = 0; row < vis && (gp->mod_top + row) < total_rows; row++) {
			int ridx = gp->mod_top + row;
			bool sel = (ridx == gp->mod_sel);
			if (sel) {
				c_bevel_box(c, mx + 8, ry, mw - 16, row_h, MP_SEL_HI, MP_SEL_LO,
				            MP_GOLD, MP_GOLD_HI, MP_SEL_LO, false, 1);
				c_fill(c, mx + 9, ry + 1, 2, row_h - 2, MP_GOLD_HI);
			} else {
				c_bevel_box(c, mx + 8, ry, mw - 16, row_h, MP_BAND, MP_CARD_LO,
				            MP_SUBLINE, MP_BAND_HI, MP_MODAL, false, 1);
			}

			bool is_footer_row = (!gp->browse_all && ridx == gp->matched_count) ||
			                     (gp->browse_all && ridx == gp->patches.count);

			if (is_footer_row) {
				if (!gp->browse_all) {
					char ball[40];
					snprintf(ball, sizeof ball, "BROWSE ALL PATCHES (%d)", gp->patches.count);
					c_text8(c, mx + 15, ry + 4, ball, sel ? MP_SELTXT : MP_CYAN, true, tate ? 16 : 24);
					c_narrow_clipped(c, mx + 15, ry + 14,
					                 "SHOW EVERY .IPS/.BPS IN SYSTEM FOLDER",
					                 sel ? MP_GOLD_HI : MP_DIM, false, mw - 66);
					c_micro_badge(c, mx + mw - 48, ry + (row_h - 11) / 2, 34, 11, "ALL",
					              MP_CYAN_BG, MP_CYAN, MP_WHITE);
				} else {
					c_text8(c, mx + 15, ry + 4, "BACK TO MATCHED MODS",
					        sel ? MP_SELTXT : MP_GOLD, true, tate ? 18 : 24);
					c_narrow_clipped(c, mx + 15, ry + 14,
					                 "FILTER TO THIS GAME ONLY",
					                 sel ? MP_GOLD_HI : MP_DIM, false, mw - 42);
				}
			} else {
				int pidx = gp->browse_all ? ridx : gp->matched_idx[ridx];
				const mod_patch_entry_t *pe = &gp->patches.items[pidx];
				char mname[64] = {0};
				mod_patch_match_kind_t mk = mod_patch_match_game(
					pe, gp->game_title, gp->rom_path, mname, sizeof mname);
				const char *title_s = (mk != MOD_PATCH_MATCH_NONE && mname[0])
				                      ? mname : pe->display_name;

				char kbs[20], meta[80];
				format_patch_kb(pe->size, kbs, sizeof kbs);
				if (gp->browse_all && pe->game_folder[0]) {
					snprintf(meta, sizeof meta, "%.16s \xc2\xb7 %s \xc2\xb7 %.8s",
					         pe->game_folder, kbs, pe->sha256);
				} else {
					const char *src_tag = (mk == MOD_PATCH_MATCH_FOLDER) ? "FOLDER" :
					                      (mk == MOD_PATCH_MATCH_PREFIX) ? "PREFIX" :
					                      (mk == MOD_PATCH_MATCH_EXACT)  ? "EXACT"  : "ALL";
					snprintf(meta, sizeof meta, "%s \xc2\xb7 %s \xc2\xb7 SHA:%.8s",
					         src_tag, kbs, pe->sha256);
				}

				c_text8(c, mx + 15, ry + 4, title_s, sel ? MP_SELTXT : MP_TEXT, true,
				        tate ? 12 : 20);
				c_narrow_clipped(c, mx + 15, ry + 14, meta,
				                 sel ? MP_GOLD_HI : MP_DIM, false, mw - 94);

				bool is_bps = (pe->format == MOD_PATCH_FMT_BPS);
				c_micro_badge(c, mx + mw - 84, ry + (row_h - 11) / 2, 26, 11,
				              is_bps ? "BPS" : "IPS", MP_BLUE_BG, MP_PURPLE, MP_WHITE);
				if (mk != MOD_PATCH_MATCH_NONE) {
					c_micro_badge(c, mx + mw - 54, ry + (row_h - 11) / 2, 40, 11,
					              "VALID", MP_GREEN_BG, MP_GREEN, MP_GREEN_HI);
				} else {
					c_micro_badge(c, mx + mw - 54, ry + (row_h - 11) / 2, 40, 11,
					              "PATCH", MP_AMBER_BG, MP_LINE, MP_GOLD);
				}
			}
			ry += row_h + gap;
		}
	}

	/* Selected file info strip */
	c_hline(c, mx + 8, my + mh - 36, mw - 16, MP_SUBLINE);
	char mlabel[64];
	const mod_patch_entry_t *sel_pe = game_popup_selected_patch(gp, mlabel, sizeof mlabel);
	if (sel_pe) {
		char pinfo[96];
		if (sel_pe->game_folder[0])
			snprintf(pinfo, sizeof pinfo, "FILE: %.20s/%.24s",
			         sel_pe->game_folder, sel_pe->filename);
		else
			snprintf(pinfo, sizeof pinfo, "FILE: %.42s", sel_pe->filename);
		c_narrow_clipped(c, mx + 12, my + mh - 31, pinfo, MP_CYAN, false, mw - 24);
	} else {
		c_narrow_center(c, mx, mw, my + mh - 31,
		                gp->browse_all ? "PRESS A TO RETURN TO GAME MATCHES"
		                               : "PRESS A TO BROWSE EVERY PATCH IN FOLDER",
		                MP_DIM, false);
	}

	/* Footer hints */
	c_hline(c, mx + 10, my + mh - 18, mw - 20, MP_SUBLINE);
	c_narrow_center(c, mx, mw, my + mh - 12,
	                tate ? "A: PLAY MOD   B: BACK" : "UP/DN: PICK   A: PLAY MOD   B: BACK",
	                MP_GOLD, false);
}

void game_popup_draw(const game_popup_t *gp, mod_canvas_t *c, bool dim_bg)
{
	if (!gp || !c) return;
	if (dim_bg) c_dim_backdrop(c);
	mod_canvas_reset_bounds(c);
	if (gp->view == GAME_POPUP_VIEW_MODS)
		draw_game_mods_view(gp, c);
	else
		draw_game_action_view(gp, c);
}
