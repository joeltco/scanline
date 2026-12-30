/*
 * MENU240 - a strict-240p launcher for the Wii.
 *
 * Draws a 320x240 pixel menu straight into a 240-line single-field (double-strike)
 * framebuffer: every logical pixel is one YUY2 word (two identical luma samples), so
 * there is no chroma bleed and no interlace flicker on a CRT.
 *
 * Games and System toggle with Select.
 */
#include <gccore.h>
#include <wiiuse/wpad.h>
#include <ogc/machine/processor.h>
#include <ogc/wiilaunch.h>
#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <sys/statvfs.h>
#include <time.h>
#include "menu_nav.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <malloc.h>

#include "font8x8_basic.h"
#include "app_booter_bin.h"
#include "return_bin.h"
#include "wii_crashlog.h"
#include "usbpad.h"
#include "press.h"
#include "art.h"
#include "bgm.h"
#include "wiilink.h"
#include "pin.h"

#include "launch.h"
#include "reload.h"
#include "wiiware.h"
#include "video_codes.h"
#include <bearssl.h>
#include "update.h"
#define SELF_DIR "menu240"

/* ------------------------------------------------------------------ video */

#define W 320
#define H 240
#define TW 240
#define TH 320

static GXRModeObj *rmode;
static u32 *xfb[2];
static int sd_ok = 0;
static int cur_xfb = 0;
static u32 *fb;            /* back buffer being drawn: W words per line */
static int y_off = 0;      /* PAL 264-line mode centres the 240-line picture */
static const char *mode_name = "";
static bool rot90 = false; /* TATE portrait canvas (240x320 -> 90 deg CCW in XFB) */

static u32 yuy2(int r, int g, int b)
{
	int y  = (( 66 * r + 129 * g +  25 * b + 128) >> 8) + 16;
	int cb = ((-38 * r -  74 * g + 112 * b + 128) >> 8) + 128;
	int cr = ((112 * r -  94 * g -  18 * b + 128) >> 8) + 128;
	return ((u32)y << 24) | (cb << 16) | (y << 8) | cr;
}

enum { C_BG, C_BAND, C_LINE, C_TEXT, C_DIM, C_GOLD, C_SEL, C_SELTXT, C_SHADOW,
       C_RED, C_GREEN, C_BLUE, C_PURPLE, C_CYAN, C_ORANGE, C_PINK, C_GREY, C_WHITE, C_YELLOW,
       C_CARD, C_SUBLINE, C_SELRED, C_MODAL, C_GREEN_BG, C_COUNT };
static u32 pal[C_COUNT];

static void init_palette(void)
{
	pal[C_BG]     = yuy2(0x19, 0x17, 0x15);
	pal[C_BAND]   = yuy2(0x30, 0x2c, 0x27);
	pal[C_LINE]   = yuy2(0x88, 0x74, 0x5a);
	pal[C_TEXT]   = yuy2(0xed, 0xe5, 0xd6);
	pal[C_DIM]    = yuy2(0xc5, 0xb9, 0xa5);
	pal[C_GOLD]   = yuy2(0xf5, 0xc1, 0x7e);
	pal[C_SEL]    = yuy2(0x79, 0x54, 0x33);
	pal[C_SELTXT] = yuy2(0xff, 0xff, 0xff);
	pal[C_SHADOW] = yuy2(0x00, 0x00, 0x00);
	pal[C_RED]    = yuy2(0xe0, 0x50, 0x50);
	pal[C_GREEN]  = yuy2(0x58, 0xc8, 0x70);
	pal[C_BLUE]   = yuy2(0x50, 0x90, 0xf0);
	pal[C_PURPLE] = yuy2(0xb0, 0x88, 0xf0);
	pal[C_CYAN]   = yuy2(0xc7, 0xb2, 0x8d);
	pal[C_ORANGE] = yuy2(0xf0, 0x90, 0x40);
	pal[C_PINK]   = yuy2(0xf0, 0x80, 0xc0);
	pal[C_WHITE]  = yuy2(255, 255, 255);
	pal[C_YELLOW] = yuy2(255, 220, 32);
	pal[C_GREY]   = yuy2(0xa0, 0xa0, 0xa0);
	pal[C_CARD]     = yuy2(0x21, 0x1e, 0x1b);
	pal[C_SUBLINE]  = yuy2(0x4d, 0x42, 0x35);
	pal[C_SELRED]   = yuy2(0x63, 0x24, 0x20);
	pal[C_MODAL]    = yuy2(0x14, 0x12, 0x10);
	pal[C_GREEN_BG] = yuy2(0x1d, 0x45, 0x28);
}

static GXRModeObj *pick_240p_mode(void)
{
	mode_name = "240P NTSC";
	return &TVNtsc240Ds;

}

#ifndef FORWARDER
static void title_screen(unsigned frame, bool loading);
#endif

static void video_init(void)
{
	VIDEO_Init();
	rmode = pick_240p_mode();

	/* 640 wide in the framebuffer = 320 words of YUY2 per line */
	xfb[0] = (u32 *)MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	xfb[1] = (u32 *)MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	y_off = (rmode->xfbHeight - H) / 2;
	if (y_off < 0) y_off = 0;
	init_palette();
	for (int i = 0; i < 2; i++)
		for (u32 n = 0; n < (u32)(rmode->fbWidth / 2) * rmode->xfbHeight; n++)
			xfb[i][n] = pal[C_BG];
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	/* Present a complete title on the first VI flush and leave it up during scanning. */
	fb = xfb[0] + y_off * (rmode->fbWidth / 2);
	title_screen(0, true);
#endif
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
	cur_xfb = 1;
	fb = xfb[cur_xfb] + y_off * (rmode->fbWidth / 2);
}

static void flip(void)
{
	bgm_poll();
	VIDEO_SetNextFramebuffer(xfb[cur_xfb]);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	cur_xfb ^= 1;
	fb = xfb[cur_xfb] + y_off * (rmode->fbWidth / 2);
}

static inline void px_put(int x, int y, u32 v)
{
	if (rot90) {
		if ((unsigned)x < TW && (unsigned)y < TH)
			fb[(239 - x) * W + y] = v;
	} else {
		if ((unsigned)x < W && (unsigned)y < H)
			fb[y * W + x] = v;
	}
}

static void fill(int x, int y, int w, int h, int c)
{
	int cw = rot90 ? TW : W, ch = rot90 ? TH : H;
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > cw) w = cw - x;
	if (y + h > ch) h = ch - y;
	if (w <= 0 || h <= 0) return;
	u32 v = pal[c];
	if (rot90) {
		for (int i = 0; i < w; i++) {
			u32 *p = fb + (239 - (x + i)) * W + y;
			for (int j = 0; j < h; j++) p[j] = v;
		}
		return;
	}
	for (int j = 0; j < h; j++) {
		u32 *p = fb + (y + j) * W + x;
		for (int i = 0; i < w; i++) p[i] = v;
	}
}

static void glyph(int x, int y, unsigned char ch, int c, int left, int right)
{
	int cw = rot90 ? TW : W, ch_h = rot90 ? TH : H;
	if (left < 0) left = 0;
	if (right > cw) right = cw;
	if (ch > 127) ch = '?';
	const unsigned char *g = font8x8_basic[ch];
	u32 v = pal[c];
	for (int j = 0; j < 8; j++) {
		int yy = y + j;
		if (yy < 0 || yy >= ch_h) continue;
		unsigned char bits = g[j];
		for (int i = 0; i < 8; i++)
			if (bits & (1 << i)) {
				int xx = x + i;
				if (xx >= left && xx < right) px_put(xx, yy, v);
			}
	}
}

/* text with a 1px drop shadow; max chars, returns width drawn */
static int clipped_text(int x, int y, const char *s, int c, int max, int left, int right)
{
	int n = 0;
	for (; *s && (max < 0 || n < max); s++, n++) {
		unsigned char ch = (unsigned char)toupper((unsigned char)*s);
		glyph(x + n * 8 + 1, y + 1, ch, C_SHADOW, left, right);
		glyph(x + n * 8, y, ch, c, left, right);
	}
	return n * 8;
}

static int text(int x, int y, const char *s, int c, int max)
{
	return clipped_text(x, y, s, c, max, 0, rot90 ? TW : W);
}

static void text_right(int xr, int y, const char *s, int c)
{
	text(xr - (int)strlen(s) * 8, y, s, c, -1);
}

static void text_center(int y, const char *s, int c)
{
	int cw = rot90 ? TW : W;
	text((cw - (int)strlen(s) * 8) / 2, y, s, c, -1);
}

/* ---------------------------------------------------------- opening title */

/* RGB constants are converted once per span, never blended in the XFB. */
static u32 ink(unsigned rgb)
{
	return yuy2(rgb >> 16, (rgb >> 8) & 255, rgb & 255);
}

static u32 ramp(unsigned a, unsigned b, int t, int end)
{
	int s = end - t;
	return yuy2(((a >> 16)*s + (b >> 16)*t) / end,
	            (((a >> 8) & 255)*s + ((b >> 8) & 255)*t) / end,
	            ((a & 255)*s + (b & 255)*t) / end);
}

#ifndef FORWARDER
static void span(int x, int y, int len, u32 color)
{
	u32 *p = fb + y*W + x;
	for (int i = 0; i < len; i++) p[i] = color;
}

static void sky(unsigned frame)
{
	/* The glow only reaches the base of the system strip. */
	for (int y = 0; y < 166; y++) {
		u32 c = y < 112 ? ramp(0x0c0b0f, 0x201719, y, 112) :
		        y < 140 ? ramp(0x201719, 0x562022, y-112, 28) :
		        y < 156 ? ramp(0x562022, 0xc44022, y-140, 16) :
		                  ramp(0xc44022, 0xffb84a, y-156, 9);
		span(0, y, W, c);
	}

	/* A fixed seed keeps the constellations still. Only luminance varies. */
	u32 seed = 1702;
	for (int i = 0; i < 154; i++) {
		seed = seed * 1664525u + 1013904223u;
		int x = 2 + (seed >> 16) % 316, y = 2 + (seed & 255) % 135;
		if ((y >= 12 && y <= 19) || (y >= 35 && y <= 83 && x > 27 && x < 293) ||
		    (y >= 84 && y <= 115 && x > 38 && x < 282) ||
		    (y >= 116 && y < 131 && x > 31 && x < 289) ||
		    (y >= 131 && x > 17 && x < 303)) continue;
		int light = abs((int)((frame/2 + (seed >> 8)) & 127) - 64);
		u32 c = ramp(0x433231, i % 5 ? 0xa88565 : 0xffe9b1, light, 64);
		fb[y*W+x] = c;
		if (!(i % 11) && light > 36) {
			u32 ray = ramp(0x322422, 0xc58242, light-36, 28);
			fb[y*W+x-1] = fb[y*W+x+1] = fb[(y-1)*W+x] = fb[(y+1)*W+x] = ray;
		}
	}

	/* Striped setting sun, with two layers of low, stepped foothills. */
	for (int y = 144; y < 166; y++) {
		if (y == 153 || y == 157 || y == 160 || y == 162 || y == 164) continue;
		int r = 0;
		while (r*r + (166-y)*(166-y) < 23*23) r++;
		span(160-r, y, 2*r, ramp(0xfff3ba, 0xffa31e, y-144, 22));
	}
	static const u8 ridge[2][21] = {
		{ 22,16,23,15,20,12,17, 9, 7, 3, 2, 3, 8, 6,14,12,20,16,22,17,23 },
		{ 11,19,13,16, 8,10, 5, 7, 3, 2, 0, 1, 3, 6, 4, 9, 7,14,11,19,13 }
	};
	for (int layer = 0; layer < 2; layer++) {
		u32 rock = ink(layer ? 0x28151b : 0x752327);
		u32 rim = ink(layer ? 0x491e21 : 0xab3723);
		for (int x = 0; x < W; x++) {
			const u8 *p = &ridge[layer][x/16];
			int h = (p[0]*(16-x%16) + p[1]*(x%16))/16 + ((x/2 ^ (x>>3)) & 1);
			for (int j = 1; j <= h; j++) fb[(166-j)*W+x] = j == h ? rim : rock;
		}
	}
}

static void grid(unsigned frame)
{
	int pulse = abs((int)(frame % 180) - 90);
	span(0, 166, W, ramp(0xfa8d30, 0xffdc77, pulse, 90));
	span(0, 167, W, ink(0xb54a23));
	for (int z = 0; z < H-168; z++) {
		int y = 168 + z;
		u32 dark = z < 12 ? ramp(0x5c2120, 0x201419, z, 12) : ramp(0x201419, 0x110e12, z-12, 60);
		int cross = z == 1 || z == 4 || z == 9 || z == 17 || z == 30 || z == 50;
		span(0, y, W, cross ? ramp(0xb64925, 0x572722, z, 72) : dark);
		u32 line = ramp(0x9a3823, 0x49201e, z, 72);
		/* Half a cell either side of centre, projected from a vanishing point. */
		for (int n = 1; n <= 39; n += 2) {
			int x = (z+12)*n/3;
			if (x >= W/2) break;
			int last = (z+11)*n/3;
			int width = x > last ? x-last : 1;
			span(159-x, y, width, line);
			span(160+x-width+1, y, width, line);
		}
	}
}

static void title_rules(void)
{
	for (int side = -1; side <= 1; side += 2) {
		int y = 120 + side*100;
		span(16, y, 288, ink(0x9b6033));
		span(20, y+side*3, 280, ink(0x5f3b28));
		for (int x = 16; x <= 298; x += 282) {
			int right = x == 298;
			span(x, y, 6, ink(0xffc768));
			span(x+right*2, y+side, 4, ink(0xca7534));
			span(x+right*4, y+side*2, 2, ink(0x8c4424));
		}
		for (int j = -3; j <= 3; j++) {
			int r = 4 - abs(j);
			span(160-r, y+j, r*2, ink(0xf6ae47));
		}
	}
}

#endif

/* Hand-cut SCANLINE letterforms. Coordinates before shear, 38 rows high. */
static int letter(char ch, int x, int y)
{
	int edge = y < 19 ? y : 37-y;
	int cut = edge < 6 ? 6-edge : 0;
	switch (ch) {
	case 'S':
		if (y < 8) return x >= cut && x < 30-cut;
		if (y < 15) return x < 10 || (y < 11 && x >= 20);
		if (y < 23) return x >= y-17 && x < 30-(20-y);
		if (y < 30) return x >= 20 || (y >= 27 && x < 10);
		return x >= cut && x < 30-cut;
	case 'C':
		return x >= cut && x < 30-cut && (edge < 8 || x < 10 || (edge < 14 && x >= 20));
	case 'A':
		if (y < 8) return x >= cut && x < 30-cut;
		return x < 10 || x >= 20 || (y >= 19 && y < 27);
	case 'N':
		return x < 9 || x >= 21 || (x >= (y*18)/38 && x < 12+(y*18)/38);
	case 'L': return x < 10 || y >= 30;
	case 'I': return 1;
	case 'E': return x < 10 || edge < 8 || (y >= 15 && y < 23 && x < 24);
	default: return 0;
	}
}

static const u8 (*wordmark_mask(void))[W]
{
	static u8 mask[40][W];
	static int ready;
	static const int widths[] = {30,30,30,30,26,11,30,28};
	if (!ready) {
		int left = 31;
		for (int i = 0; i < 8; i++) {
			for (int y = 0; y < 38; y++)
				for (int x = 0; x < widths[i]; x++)
					mask[y+1][left+x+(37-y)/5] = letter("SCANLINE"[i], x, y);
			left += widths[i]+5;
		}
		ready = 1;
	}
	return mask;
}

#ifndef FORWARDER
static void wordmark(unsigned frame)
{
	const u8 (*mask)[W] = wordmark_mask();
	u32 black = pal[C_SHADOW], bronze = ink(0x873716), gold = ink(0xe78829);
	u32 cream = ink(0xfff8cf), shine = ink(0xffffff);
	for (int y = 1; y <= 38; y++) {
		for (int x = 30; x < 290; x++) {
			if (!mask[y][x]) continue;
			int k = (37+y)*W+x;
			fb[k+6*W+2] = fb[k+5*W+2] = black;
			fb[k+4*W] = fb[k+3*W] = bronze;
			fb[k+2*W] = fb[k+W] = gold;
		}
	}
	for (int y = 1; y <= 38; y++) {
		u32 face = y < 19 ? ramp(0xffb037, 0xfff6ce, y, 18) :
		           y < 22 ? ramp(0xffed9f, 0xe77919, y-19, 2) :
		                     ramp(0xeb801c, 0xffcf56, y-22, 16);
		int sweep = (int)(frame % 360)*4 - 80 - y/2;
		for (int x = 30; x < 290; x++) {
			if (!mask[y][x]) continue;
			u32 c = face;
			if (!mask[y][x+1] || (!mask[y+1][x] && mask[y][x-1])) c = bronze;
			else if (!mask[y][x-1] || !mask[y-1][x]) c = cream;
			else if (x == sweep || x-sweep == 4) c = shine;
			else if (abs(x-sweep) < 3) c = cream;
			fb[(37+y)*W+x] = c;
		}
	}
}

static void badge(void)
{
	/* Tapered stripes echo the amber, orange and red 1702 trim. */
	for (int j = 0; j < 3; j++) {
		int len = 77-j*14;
		u32 c = ink(j == 0 ? 0xffbc46 : j == 1 ? 0xe76b26 : 0xaa3024);
		for (int i = 0; i < 3; i++) {
			int w = len-i;
			span(119-w, 93+j*5+i, w, c);
			span(201, 93+j*5+i, w, c);
		}
	}
	for (int j = 0; j < 26; j++) {
		int e = j < 13 ? j : 25-j;
		int w = 42 - (e < 5 ? 5-e : 0);
		span(160-w, 88+j, w*2, pal[C_SHADOW]);
		span(160-w, 86+j, w*2, ink(j < 13 ? 0xffcd66 : 0xc86b29));
		if (e) span(161-w, 86+j, w*2-2, ink(0x582017));
		if (e >= 2) span(162-w, 86+j, w*2-4, ramp(0xc34125, 0x741522, j, 25));
	}
	/* Lowercase p has a real descender. Each bit is a 2x2 pixel block. */
	static const u8 mark[4][9] = {
		{62,99, 3,14,56, 96,127,127, 0},
		{14,30,54,102,127,127, 6,  6, 0},
		{62,99,99, 99, 99, 99,99, 62, 0},
		{ 0, 0,126,99, 99, 99,126,96,96}
	};
	for (int pass = 1; pass >= 0; pass--)
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 9; j++)
				for (int x = 0; x < 7; x++)
					if (mark[i][j] & (64>>x))
						fill(129+i*16+x*2+pass, 90+j*2+pass*2, 2, 2,
						     pass ? C_SHADOW : j < 5 ? C_SELTXT : C_GOLD);
}

/* All 26 systems in launch.c, grouped to fit cleanly inside 240p CRT overscan. */
static const char *const title_strips[] = {
	"NES  FDS  SNES  GB  GBC  GBA",
	"GENESIS  SEGA CD  SMS  GG  PS1",
	"ARCADE  WIIWARE  DOS/FPS  HOMEBREW",
	"MSX  MSX2  TG16  SGX  NGP  NGPC",
	"WSC  ATARI 2600  5200  7800  LYNX",
};

static void title_strip(int y, const char *s)
{
	int len = (int)strlen(s);
	int x0 = (W - len * 8) / 2;
	text(x0, y, s, C_DIM, -1);
	for (int i = 0; i + 1 < len; i++) {
		if (s[i] == ' ' && s[i + 1] == ' ') {
			int cx = x0 + (i + 1) * 8;
			fill(cx - 1, y + 2, 3, 3, C_GOLD);
			i++;
		}
	}
}

static void title_screen(unsigned frame, bool loading)
{
	sky(frame);
	grid(frame);
	title_rules();
	/* Dynamic version badge strictly inside 16px CRT overscan safe area (x:16..304, y:16..224). */
	{
		const char *ver = UPDATE_VERSION_STR;
		int tw = (int)strlen(ver) * 8;
		int pw = tw + 8;
		int ph = 12;
		int px = 302 - pw;
		int py = 23;
		fill(px, py, pw, ph, C_MODAL);
		span(px, py, pw, ink(0x9b6033));
		span(px, py + ph - 1, pw, ink(0x5f3b28));
		fill(px, py, 1, ph, C_LINE);
		fill(px + pw - 1, py, 1, ph, C_LINE);
		text(px + 4, py + 2, ver, C_GOLD, -1);
	}
	wordmark(frame);
	badge();
	text_center(119, "WII CRT CONSOLE SYSTEM", C_TEXT);
	unsigned page = loading ? 0u :
	                (frame / 120u) % (unsigned)(sizeof(title_strips) / sizeof(title_strips[0]));
	title_strip(133, title_strips[page]);

	if (loading || frame % 84 < 62) {
		const char *label = loading ? "LOADING LIBRARY..." : "PRESS ANY BUTTON";
		for (int j = -8; j <= 8; j++) {
			int w = 85 - (abs(j) > 4 ? abs(j)-4 : 0);
			span(160-w, 194+j, w*2, ink(0x140f12));
		}
		if (!loading) {
			for (int i = -4; i <= 4; i++) {
				fill(85, 194+i, 5-abs(i), 1, C_GOLD);
				fill(230+abs(i), 194+i, 5-abs(i), 1, C_GOLD);
			}
		}
		text_center(191, label, C_TEXT);
	}
	const char *wl_ban = wiilink_banner();
	if (wl_ban[0]) text_center(206, wl_ban, C_GOLD);
}
#endif

/* ------------------------------------------------------------------ input */

static int held_prev = 0, repeat_ctr = 0, title_held = 0;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static unsigned char pad_lay[5]; /* 0:pad2, 1:gen, 2:face4, 3:trigger, 4:menu_swap */
static bool ab_swap_guard = false;
#endif
enum { PAD_NONE, PAD_USB, PAD_GC, PAD_WII };
static int active_pad;
static u32 last_pad_ok = 0;
static bool input_active;
enum { RELEASE_FRAMES = 6 };
static int wake_release;

static u32 remote_buttons(int ch, u32 type)
{
	u32 mask = 0x1f9f;
	if (type == WPAD_EXP_CLASSIC) mask |= 0xffff0000u;
	if (type == WPAD_EXP_NUNCHUK) mask |= WPAD_NUNCHUK_BUTTON_Z | WPAD_NUNCHUK_BUTTON_C;
	return WPAD_ButtonsHeld(ch) & mask;
}

static int read_held(void)
{
	int k = 0;
	input_active = false;
	WPAD_ScanPads();
	last_pad_ok = PAD_ScanPads();
	bool remote = false;
	for (int ch = 0; ch < 4; ch++) {
		u32 wtype = 0;
		if (WPAD_Probe(ch, &wtype) == WPAD_ERR_NONE) {
			u32 b = remote_buttons(ch, wtype);
			remote = true;
			if (b) {
				input_active = true;
				active_pad = PAD_WII;
			}
			if (wtype == WPAD_EXP_NUNCHUK || wtype == WPAD_EXP_CLASSIC) {
				expansion_t ext = {0};
				WPAD_Expansion(ch, &ext);
				if (wtype == WPAD_EXP_NUNCHUK)
					input_active |= ext.nunchuk.js.mag > 0.22f;
				else
					input_active |= ext.classic.ljs.mag > 0.22f || ext.classic.rjs.mag > 0.22f ||
					                ext.classic.l_shoulder > 0.2f || ext.classic.r_shoulder > 0.2f;
			}
			/* Wiimote held sideways is common for retro use: support both orientations */
			if (b & WPAD_BUTTON_UP)    k |= K_UP;
			if (b & WPAD_BUTTON_DOWN)  k |= K_DOWN;
			if (b & WPAD_BUTTON_LEFT)  k |= K_LEFT;
			if (b & WPAD_BUTTON_RIGHT) k |= K_RIGHT;
			if (b & (WPAD_BUTTON_A | WPAD_BUTTON_2)) k |= K_A;
			if (b & (WPAD_BUTTON_B | WPAD_BUTTON_1)) k |= K_B;
			if (b & WPAD_BUTTON_MINUS) k |= K_SELECT;
			if (b & WPAD_BUTTON_HOME)  k |= K_HOME;
			if (b & WPAD_CLASSIC_BUTTON_UP)    k |= K_UP;
			if (b & WPAD_CLASSIC_BUTTON_DOWN)  k |= K_DOWN;
			if (b & WPAD_CLASSIC_BUTTON_LEFT)  k |= K_LEFT;
			if (b & WPAD_CLASSIC_BUTTON_RIGHT) k |= K_RIGHT;
			if (b & WPAD_CLASSIC_BUTTON_A)     k |= K_A;
			if (b & WPAD_CLASSIC_BUTTON_B)     k |= K_B;
			if (b & WPAD_CLASSIC_BUTTON_FULL_L) k |= K_TABL;
			if (b & WPAD_CLASSIC_BUTTON_FULL_R) k |= K_TABR;
			if (b & WPAD_CLASSIC_BUTTON_MINUS)  k |= K_SELECT;
			if (b & WPAD_CLASSIC_BUTTON_ZL)    k |= K_ZL;
			if (b & WPAD_CLASSIC_BUTTON_ZR)    k |= K_ZR;
			if (b & WPAD_CLASSIC_BUTTON_HOME)  k |= K_HOME;
		}

		if (last_pad_ok & (1u << ch)) {
			u16 p = PAD_ButtonsHeld(ch);
			s8 sy = PAD_StickY(ch), sx = PAD_StickX(ch);
			if ((p & 0x1f7f) || abs(sx) > 50 || abs(sy) > 50) active_pad = PAD_GC;
			input_active |= (p & 0x1f7f) || abs(sx) > 22 || abs(sy) > 22 ||
			                abs(PAD_SubStickX(ch)) > 22 || abs(PAD_SubStickY(ch)) > 22 ||
			                PAD_TriggerL(ch) > 30 || PAD_TriggerR(ch) > 30;
			if ((p & PAD_BUTTON_UP) || sy > 50)     k |= K_UP;
			if ((p & PAD_BUTTON_DOWN) || sy < -50)  k |= K_DOWN;
			if ((p & PAD_BUTTON_LEFT) || sx < -50)  k |= K_LEFT;
			if ((p & PAD_BUTTON_RIGHT) || sx > 50)  k |= K_RIGHT;
			if (p & PAD_BUTTON_A) k |= K_A;
			if (p & PAD_BUTTON_B) k |= K_B;
			if (p & PAD_TRIGGER_L) k |= K_TABL;
			if (p & PAD_TRIGGER_R) k |= K_TABR;
			if (p & PAD_TRIGGER_Z) k |= K_SELECT;
			if (p & PAD_BUTTON_START) k |= K_HOME;
		}
	}
	int usb = usbpad_read();
	bool connected = usbpad_count() > 0;
	if (usb) active_pad = PAD_USB;
	if (!active_pad || (active_pad == PAD_USB && !connected) ||
	    (active_pad == PAD_GC && !last_pad_ok) || (active_pad == PAD_WII && !remote))
		active_pad = connected ? PAD_USB : last_pad_ok ? PAD_GC : remote ? PAD_WII : PAD_NONE;
	k |= usb;   /* USBPAD_* bits match K_* */
	input_active |= k != 0 || usbpad_active();
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	if (pad_lay[4]) {
		int ab = k & (K_A | K_B);
		k &= ~(K_A | K_B);
		if (ab & K_A) k |= K_B;
		if (ab & K_B) k |= K_A;
	}
#endif
	crashlog_input(k);
	return k;
}

/* pressed-this-frame, with auto-repeat for the d-pad */
static int read_keys(int held)
{
	/* A stick can cross the navigation threshold after waking. Also tolerate
	   brief gaps in controller reports before allowing any menu action. */
	if (wake_release) {
		if (input_active) wake_release = RELEASE_FRAMES;
		else if (!--wake_release) title_held = 0;
		return 0;
	}
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	/* Wait for A/B release after toggling MENU A/B so swapping OK/BACK never
	   fires BACK on the very same physical button press. */
	if (ab_swap_guard) {
		if (!(held & (K_A | K_B))) ab_swap_guard = false;
		else held &= ~(K_A | K_B);
	}
#endif
	/* Consume the opening press, including D-pad repeat, through release. */
	title_held &= held;
	held &= ~title_held;
	static int jump_timer;
	int down = (held & ~held_prev & ~K_JUMP) | jump_event(held, held_prev, &jump_timer);
	int dirs = held & (K_UP | K_DOWN | K_LEFT | K_RIGHT);
	if (dirs && dirs == (held_prev & (K_UP | K_DOWN | K_LEFT | K_RIGHT))) {
		if (++repeat_ctr >= 15 && repeat_ctr % (repeat_ctr >= 50 ? 2 : 3) == 0) down |= dirs;
	} else repeat_ctr = 0;
	held_prev = held;
	return down;
}

/* ------------------------------------------------------------------ power */

static volatile int power_req = 0, reset_req = 0;
static void cb_power(void) { power_req = 1; }
static void cb_wpad_power(s32 chan) { (void)chan; power_req = 1; }
static void cb_reset(u32 irq, void *ctx) { (void)irq; (void)ctx; reset_req = 1; }
static void wiilink_service(void);

#ifndef SCREENSAVER_FRAMES
#define SCREENSAVER_FRAMES (180u * (rmode == &TVPal264Ds ? 50u : 60u))
#endif

/* Called only from the interactive screens, after sampling every controller. */
static bool screensaver(unsigned *idle)
{
	if (input_active) {
		*idle = 0;
		return false;
	}
	if (++*idle < SCREENSAVER_FRAMES) return false;
	*idle = 0;

	const u8 (*mask)[W] = wordmark_mask();
	static const unsigned colors[] = {0x337e86, 0x88632e, 0x88443b, 0x32825a};
	/* Half-size title lettering, cropped to the first and last lit columns. */
	enum { WIDTH = 128, HEIGHT = 19, FADE = 24 };
	int x = 47, y = 84, dx = 1, dy = 1;
	int from = 0, to = 0, fade = FADE;
	u32 black = ink(0x000000);
	while (!power_req && !reset_req) {
		/* Clear each XFB in turn, including PAL padding, before presenting it. */
		for (unsigned i = 0; i < (rmode->fbWidth / 2u) * rmode->xfbHeight; i++)
			xfb[cur_xfb][i] = black;
		u32 color = ramp(colors[from], colors[to], fade, FADE);
		for (int j = 0; j < HEIGHT; j++)
			for (int i = 0; i < WIDTH; i++)
				if (mask[1+2*j][33+2*i]) fb[(y+j)*W+x+i] = color;
		wiilink_service();
		flip();
		int held = read_held();
		if (input_active) {
			title_held = held;
			held_prev = repeat_ctr = 0;
			break;
		}
		if (fade < FADE) fade++;
		x += dx;
		y += dy;
		bool edge_x = x <= 16 || x >= W-16-WIDTH;
		bool edge_y = y <= 16 || y >= H-16-HEIGHT;
		if (edge_x) dx = -dx;
		if (edge_y) dy = -dy;
		if ((edge_x || edge_y) && fade == FADE) {
			from = to;
			to = (to+1) % 4;
			fade = 0;
		}
	}
	return true;
}

static bool bgm_allowed = false;

#ifndef FORWARDER
static void wait_for_start(bool from_menu)
{
	/* Strict rule: NO music on the Title Screen (cold boot or Back from root). */
	rot90 = false;
	bgm_allowed = false;
	bgm_stop();

	/* Only a fresh press of a real button leaves the title. See press.h.
	   Sticks and analog axes are ignored, as are extension bits that do not
	   belong to the extension the Wii Remote reports. */
	unsigned idle = 0;
	press_t wpad[4], pad[4], usb[4];
	memset(wpad, 0, sizeof(wpad));
	memset(pad, 0, sizeof(pad));
	memset(usb, 0, sizeof(usb));
	bool entry_settled = !from_menu;
	int entry_rel = 0;
	int entry_held = from_menu ? (read_held() | K_B) : 0;
	for (unsigned frame = 0; !power_req && !reset_req; frame++) {
		int held = read_held();
		if (!entry_settled) {
			if ((held & entry_held) == 0) {
				if (++entry_rel >= RELEASE_FRAMES) entry_settled = true;
			} else {
				entry_rel = 0;
			}
		}
		if (screensaver(&idle)) {
			if (power_req || reset_req) break;
			/* A held wake button must first qualify as released again. */
			memset(wpad, 0, sizeof(wpad));
			memset(pad, 0, sizeof(pad));
			memset(usb, 0, sizeof(usb));
		}
		int pressed = 0;
		for (int ch = 0; ch < 4; ch++) {
			u32 type = 0;
			bool on = WPAD_Probe(ch, &type) == WPAD_ERR_NONE;
			pressed |= press_update(&wpad[ch], on ? type+1 : 0, on ? remote_buttons(ch, type) : 0);

			on = last_pad_ok & (1u << ch);
			pressed |= press_update(&pad[ch], on, on ? PAD_ButtonsHeld(ch) & 0x1f7f : 0);

			on = usbpad_ready(ch);
			pressed |= press_update(&usb[ch], on, on ? usbpad_buttons(ch) : 0);
		}
		if (entry_settled && pressed) {
			if (sd_ok && !confirm_image(BUILD_ID)) SYS_Report("Scanline: slot not confirmed\n");
			audio_play_sfx(SFX_SELECT);
			/* Close the picture to a slit over eight fields. */
			for (int step = 1; step <= 8 && !power_req && !reset_req; step++) {
				int h = step*15;
				fill(0, 0, W, h, C_BG);
				fill(0, H-h, W, h, C_BG);
				flip();
				title_held = read_held();
			}
			break;
		}
		title_screen(frame, false);
		wiilink_service();
		flip();
	}
}
#endif

/* ------------------------------------------------------------------ entries */


enum { A_ART = -1, A_LIBRARY, A_FOLDER, A_GAME, A_WARE, A_ONLINE, A_WIIMENU, A_HBC, A_MUSIC, A_PADLAYOUT, A_TRIGGER, A_MENUSWAP, A_WIILINK, A_CHANGEPIN, A_REBOOT, A_POWEROFF, A_UPDATE, A_ENGINES };

typedef struct {
	char name[192];
	char tag[8];
	int tag_color;
	char detail[64];
	int action;
	u64 tid;
	char path[ROM_PATH];
} entry_t;

typedef struct { entry_t *e; int n, cap, sel, top; } list_t;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
/* Override libdvm's 4-page (128 KB) default SD sector cache to 16 pages (512 KB)
 * so ROM directories, FAT tables, and BGM streams never evict each other. */
unsigned g_dvmDefaultCachePages = 16;
#endif

static list_t lists[T_COUNT];
static rail_t game_rail;
static int library = -1, active_folder;
static bool offer_art;
static int incomplete;
static void splash(const char *, const char *);

static entry_t *add_entry(list_t *l)
{
	if (l->n == l->cap) {
		int cap = l->cap ? l->cap + 128 : 32;
		entry_t *next = realloc(l->e, cap * sizeof(entry_t));
		if (!next) { incomplete = 1; return NULL; }
		l->cap = cap;
		l->e = next;
	}
	entry_t *e = &l->e[l->n++];
	memset(e, 0, sizeof(*e));
	return e;
}

static int cmp_entry(const void *a, const void *b)
{
	const entry_t *x = a, *y = b;
	int cmp = strcasecmp(x->name, y->name);
	return cmp ? cmp : strcasecmp(x->path, y->path);
}

static int add_rom(const char *path, const char *title)
{
	bgm_poll();
	entry_t *e = add_entry(&lists[T_GAMES]);
	if (!e) return 0;
	e->action = A_GAME;
	strcpy(e->path, path);
	const char *name = strrchr(path, '/') + 1;
	const char *dot = strrchr(name, '.');
	const char *ext = dot+1;
	if (title) snprintf(e->name, sizeof(e->name), "%s", title);
	else rom_display_name(e->name, sizeof(e->name), path);
	strcpy(e->tag, systems[library].tag);
	e->tag_color = C_GOLD;
	const char *folder = name-1;
	while (folder>path && folder[-1]!='/') folder--;
	if (library == HOMEBREW)
		snprintf(e->detail, sizeof(e->detail), "WII HOMEBREW  %.*s", (int)(name-1-folder), folder);
	else if (library != ARCADE && library != ARCADE_TATE)
		snprintf(e->detail, sizeof(e->detail), "%s  %s", ext, systems[library].name);
	else
		snprintf(e->detail, sizeof(e->detail), "%s  %.*s", ext, (int)(name-1-folder), folder);
	return 1;
}

/* Load only one console's list at a time to keep MEM1 usage low. */
static void ware_entry(entry_t *e, const channel_t *game)
{
	e->action = A_WARE;
	e->tid = game->tid;
	strcpy(e->name, game->name);
	strcpy(e->tag, "240P");
	e->tag_color = C_GOLD;
	snprintf(e->detail, sizeof(e->detail), "WIIWARE 240P  %s  GECKO", game->id);
}

static void games(int core, int folder, bool restoring)
{
	list_t *l = &lists[T_GAMES];
	int previous = library, parent_row = active_folder-1;
	library = core;
	active_folder = folder;
	l->n = l->sel = l->top = 0;
	if (core < 0) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		{
			entry_t *e = add_entry(l);
			if (e) {
				e->action = A_ONLINE;
				strcpy(e->name, "SCANLINE ONLINE");
				strcpy(e->tag, "NET");
				e->tag_color = C_GREEN;
				strcpy(e->detail, "NES / SNES / GENESIS / ARCADE NETPLAY");
			}
		}
#endif
		for (int i=0; i<ROOT_LIBRARIES; i++) {
			int id = game_order[i];
			entry_t *e = add_entry(l);
			if (!e) break;
			e->action = A_LIBRARY;
			e->tid = id;
			strcpy(e->name, systems[id].name);
			strcpy(e->tag, ">");
			e->tag_color = C_GOLD;
			if (id == WIIWARE) strcpy(e->detail, "MEGA MAN 9 / 10 + FFIV");
			else if (id == PCFPS) strcpy(e->detail, "DOOM  HERETIC  QUAKE  BLOOD");
			else if (id == HOMEBREW) strcpy(e->detail, "NATIVE WII HOMEBREW GAMES");
			else if (folder_name(id, 1)) strcpy(e->detail, "BROWSE GAMES AND FOLDERS");
			else strcpy(e->detail, systems[id].root);
			if (id == previous) l->sel = l->n - 1;
		}
	} else if (core == WIIWARE) {
		for (unsigned i=0; i<WARE_COUNT; i++) {
			entry_t *e = add_entry(l);
			if (!e) break;
			ware_entry(e, &wiiware[i]);
		}
	} else {
		if (!restoring && (core != ARCADE || folder))
			splash("READING GAMES", folder ? folder_name(core, folder) : systems[core].name);
		if (!folder) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
			if (core == NES || core == SNES || core == GENESIS ||
			    core == ARCADE || core == ARCADE_TATE) {
				entry_t *e = add_entry(l);
				if (e) {
					e->action = A_ONLINE;
					strcpy(e->name, "[PLAY ONLINE]");
					strcpy(e->tag, "NET");
					e->tag_color = C_GREEN;
					if (core == ARCADE_TATE)
						strcpy(e->detail, "TATE VERTICAL NETPLAY LOBBIES");
					else if (core == ARCADE)
						strcpy(e->detail, "ARCADE NETPLAY LOBBIES");
					else if (core == GENESIS)
						strcpy(e->detail, "GENESIS NETPLAY LOBBIES  GENPLUS-GX");
					else if (core == SNES)
						strcpy(e->detail, "SNES NETPLAY LOBBIES  SNES9XGX");
					else
						strcpy(e->detail, "NES NETPLAY LOBBIES  FCEUGX");
				}
			}
#endif
			for (int i=1; folder_name(core, i); ++i) {
				entry_t *e = add_entry(l);
				if (!e) break;
				e->action = A_FOLDER;
				e->tid = i;
				snprintf(e->name, sizeof(e->name), "[%s]", folder_name(core, i));
				strcpy(e->tag, ">");
				e->tag_color = C_GOLD;
				snprintf(e->detail, sizeof(e->detail), "%s / %s",
				         core == ARCADE ? "ARCADE" : systems[core].tag, folder_name(core, i));
			}
			if (core == ARCADE) {
				entry_t *e = add_entry(l);
				if (e) {
					e->action = A_LIBRARY;
					e->tid = ARCADE_TATE;
					strcpy(e->name, "[TATE]");
					strcpy(e->tag, ">");
					e->tag_color = C_GOLD;
					strcpy(e->detail, "VERTICAL GAMES  /  TOP AT LEFT");
					if (previous == ARCADE_TATE) l->sel = l->n - 1;
				}
			}
			if (previous == core && parent_row >= 0 && parent_row < l->n) l->sel = parent_row;
		}
		int first = l->n;
		bgm_begin_scan();
		if (scan_roms(core, folder, add_rom)) incomplete = 1;
		bgm_end_scan();
		if (l->n > first && core != HOMEBREW && core != PCFPS) offer_art=true;
        if (l->n > first) qsort(l->e+first, l->n-first, sizeof(entry_t), cmp_entry);
	}
	game_rail = (rail_t){0};
	for (int i = 0; i < l->n; i++)
		if (l->e[i].action == A_GAME || l->e[i].action == A_WARE)
			rail_add(&game_rail, i, l->e[i].name[0]);
}

static bool music = true;
#define MUTE_FILE "sd:/menu240/mute"

static pin_store_t pin_store;
static pin_guard_t pin_guard;
static int power_arm_action = 0;
static int power_arm_timer = 0;

static void build_system_tab(void)
{
	list_t *l = &lists[T_SYSTEM];
	static const struct { const char *name, *detail; int action; } fixed[] = {
		{ "MENU MUSIC",       "TOGGLE MENU MUSIC",                A_MUSIC },
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		{ "BUTTON LAYOUT",    "CONFIGURE USB BUTTONS",            A_PADLAYOUT },
		{ "PAUSE TRIGGER",    "IN-GAME PAUSE TRIGGER",            A_TRIGGER },
		{ "MENU A/B",         "SWAP OK AND BACK IN MENUS",        A_MENUSWAP },
		{ "WIILINK",          "WIRELESS SD ACCESS",               A_WIILINK },
		{ "CHECK FOR UPDATES", "SIGNED GITHUB RELEASES", A_UPDATE },
		{ "DOWNLOAD MISSING ENGINES", "GITHUB + LIBRETRO HTTPS", A_ENGINES },
		{ "DOWNLOAD MISSING THUMBNAILS", "GET TITLE AND GAMEPLAY ART", A_ART },
#endif
		{ "CHANGE PIN",       "CHANGE 4-DIGIT SECURITY PIN",      A_CHANGEPIN },
		{ "WII MENU",         "RETURN TO THE WII SYSTEM MENU",    A_WIIMENU },
		{ "HOMEBREW CHANNEL", "OPEN THE HOMEBREW CHANNEL",        A_HBC },
		{ "REBOOT",           "HOT RESET THE CONSOLE",            A_REBOOT },
		{ "POWER OFF",        "SHUT THE CONSOLE DOWN",            A_POWEROFF },
	};
	int nf = sizeof(fixed) / sizeof(fixed[0]);
	for (int i = 0; i < nf; i++) {
		entry_t *e = add_entry(l);
		if (!e) return;
		snprintf(e->name, sizeof(e->name), "%s", fixed[i].name);
		snprintf(e->detail, sizeof(e->detail), "%s", fixed[i].detail);
		e->action = fixed[i].action;
		strcpy(e->tag, "-");
		e->tag_color = C_DIM;
	}
}

/* ------------------------------------------------------------------ state */

static int tab = T_GAMES;

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
#define PADLAYOUT_FILE "sd:/menu240/padlayout.cfg"

/* Both settings formats use only strings and integers. Newlib siscanf keeps
 * the floating-point scanner out of the 576 KiB return image. */
static void load_padlayout(void)
{
	FILE *f = sd_ok ? fopen(PADLAYOUT_FILE, "rb") : NULL;
	if (!f) return;
	char line[128], k[16];
	int v;
	while (fgets(line, sizeof(line), f)) {
		if (siscanf(line, " %15[^= \t#;] = %d", k, &v) != 2) continue;
		if (!strcmp(k, "pad2")) pad_lay[0] = v ? 1 : 0;
		else if (!strcmp(k, "gen")) pad_lay[1] = v ? 1 : 0;
		else if (!strcmp(k, "face4")) pad_lay[2] = v ? 1 : 0;
		else if (!strcmp(k, "trigger")) pad_lay[3] = (v >= 0 && v <= 2) ? (unsigned char)v : 0;
		else if (!strcmp(k, "menu_swap")) pad_lay[4] = v ? 1 : 0;
	}
	fclose(f);
}

static bool save_padlayout(void)
{
	FILE *f = sd_ok ? fopen(PADLAYOUT_FILE, "wb") : NULL;
	if (!f) return false;
	int ok = fprintf(f,
		"# pad2:0=B/A,1=A/X gen:0=XAB,1=ABX face4:0=PHYS,1=XBOX trig:0=BOTH,1=MODE,2=L3R3 swap:0=AB,1=BA\n"
		"pad2 = %u\ngen = %u\nface4 = %u\ntrigger = %u\nmenu_swap = %u\n",
		pad_lay[0], pad_lay[1], pad_lay[2], pad_lay[3], pad_lay[4]) > 0;
	return fclose(f) == 0 && ok;
}
#endif

#define STATE_FILE "sd:/apps/" SELF_DIR "/last.txt"
#define OLD_STATE "sd:/apps/" SELF_DIR "/selection.txt"

static const char *selection_key(const entry_t *e)
{
	if (e->action == A_GAME) return e->path;
	const channel_t *game = e->action == A_WARE ? channel_by_tid(e->tid) : NULL;
	return game ? game->id : e->name;
}

static bool save_state(bool resume)
{
	if (!sd_ok) return false;
	FILE *f = fopen(STATE_FILE, "w");
	if (!f) return false;
	list_t *l = &lists[tab == T_SYSTEM ? T_SYSTEM : T_GAMES];
	int ok = fprintf(f, "%d %d %d %d %d\n%s\n", saved_view(tab), tab == T_GAMES ? library : -1,
	                 l->sel, resume, tab == T_GAMES ? active_folder : 0, l->n ? selection_key(&l->e[l->sel]) : "") > 0;
	return fclose(f) == 0 && ok;
}

static bool load_state(void)
{
	if (!sd_ok) return false;
	const char *files[] = {STATE_FILE, OLD_STATE};
	for (unsigned j=0; j<2; ++j) {
		FILE *f = fopen(files[j], "r");
		if (!f) continue;
		char line[ROM_PATH+2];
		int t, core = -1, sel = 0, resume = 0, folder = 0;
		int fields = fgets(line, sizeof(line), f) ?
			siscanf(line,"%d %d %d %d %d",&t,&core,&sel,&resume,&folder) : 0;
		bool have_key = fgets(line, sizeof(line), f) != NULL;
		fclose(f);
		if (fields != 2 && fields != 4 && fields != 5) continue;
		t = restored_view(t);
		if (!have_key || t<0 || t>=T_COUNT || core < -1 || core>=CORES ||
		    sel<0 || (resume!=0 && resume!=1)) continue;
		line[strcspn(line, "\r\n")] = 0;
		if (t == T_GAMES && core == -1 && !strcmp(line, "ARCADE TATE"))
			strcpy(line, systems[ARCADE].name);
		if (t == T_GAMES && core == ARCADE_TATE && !strncmp(line, "sd:/roms/arcade-tate/", sizeof("sd:/roms/arcade-tate/")-1)) {
			char *suffix = line + sizeof("sd:/roms/arcade-tate")-1;
			memmove(line + strlen(systems[core].root), suffix, strlen(suffix)+1);
			memcpy(line, systems[core].root, strlen(systems[core].root));
		}
		/* Legacy subfolder numbers changed. The path still identifies the view. */
		if (t == T_GAMES && core >= 0 && (fields < 5 || core == NES || core == GBC || core == FDS))
			migrate_game(&core, &folder, line);
		if (folder && (t != T_GAMES || core < 0 || !folder_name(core, folder))) continue;
		tab = t;
		if (tab == T_GAMES && core >= 0) games(core, folder, true);
		list_t *l = &lists[tab];
		/* Exact row first, then stable path/ID after library changes. */
		if (sel < l->n) l->sel = sel;
		for (int i=0; i<l->n; i++) {
			int k = (l->sel+i) % l->n;
			entry_t *e = &l->e[k];
			if (!strcmp(selection_key(e), line) || (fields<4 && !strcmp(e->name,line))) {
				l->sel = k;
				break;
			}
		}
		return resume == 1;
	}
	return false;
}

/* ------------------------------------------------------------------ drawing */

#define LIST_Y 34
#define ROW_H 12
#define ROWS 13
#define X0 16
#define X1 304
#define TU0 16
#define TU1 224
#define TATE_ROWS 11

static int prog_scan_warning = 0;
static char message[64] = "";
static int message_timer = 0;
static UpdateNotify bg_upd_notify;
static int update_toast_timer = 0;

static bool has_update_available(void)
{
	return update_notify_available(&bg_upd_notify) != 0;
}

static int narrow_width(const char *s);
static void narrow_text(int x, int y, const char *s, int c);

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static unsigned char net_worker_stack[96 * 1024] ATTRIBUTE_ALIGN(32);
static UpdateNotify bg_upd_result;
static lwp_t bg_upd_thread;
static bool bg_upd_running = false;
static bool bg_upd_started_once = false;
static volatile int bg_upd_stop = 0;
static volatile int bg_upd_done = 0;
static int bg_upd_own_net = 0;
static unsigned bg_upd_delay_frames = 60;
static bool bg_upd_showcase_active = false;

static void bg_update_cancel(void);
static void bg_update_finish(void);
static void bg_update_poll(void);
#else
static inline void bg_update_cancel(void) {}
static inline void bg_update_poll(void) {}
#endif

static bool tate_mode(void)
{
	return library == ARCADE_TATE;
}

static int visible_rows(void)
{
	if (tab == T_GAMES && tate_mode()) return TATE_ROWS;
	return tab == T_GAMES && library >= 0 ? ROWS-1 : ROWS;
}

/* Leave an eight-pixel gutter between the list and the bronze frames. */
#define PANEL_X 199
#define LIST_END 190

static u32 static_frame;

static void draw_crt_static(int x, int y, int slot)
{
	int tw = rot90 ? TATE_THUMB_W : THUMB_W;
	u32 s = (static_frame + 1u) * 0x9e3779b9u ^ (slot ? 0x6c62272eu : 0x243f6a88u);
	if (!s) s = 1u;
	int bar_y = (int)((static_frame * 2u + (u32)(slot * 37)) % THUMB_H);

	for (int row = 0; row < THUMB_H; row++) {
		u32 *dst = rot90 ? NULL : (fb + (y + row) * W + x);
		int d = abs(row - bar_y);
		if (d > THUMB_H / 2) d = THUMB_H - d;
		int bar = d < 9 ? (9 - d) * 3 : 0;
		s ^= s << 13; s ^= s >> 17; s ^= s << 5;
		int scan = (row & 1) ? -10 : 4;
		int streak = ((s & 31u) == 0) ? 18 : 0;
		if (row == 0 || row == THUMB_H - 1) scan -= 16;
		int prev_l = 48;

		for (int col = 0; col < tw; col++) {
			s ^= s << 13; s ^= s >> 17; s ^= s << 5;
			u32 r = s >> 24;
			int l = 22 + (int)((r * r * 3u) >> 10) + bar + scan + streak;
			if ((s & 63u) == 0) l = (l + prev_l + 64) >> 1;
			else if (streak) l = (l * 3 + prev_l) >> 2;
			prev_l = l;
			if (l < 16) l = 16;
			else if (l > 235) l = 235;
			u32 px = ((u32)l << 24) | ((u32)l << 8) | 0x007e0081u;
			if (rot90) px_put(x + col, y + row, px);
			else dst[col] = px;
		}
	}
}

static void preview(int slot, int y)
{
	const char *label = slot ? "SNAP" : "TITLE";
	int mid = PANEL_X + THUMB_W/2, half = strlen(label)*4;
	fill(PANEL_X, y-5, THUMB_W/2-half-6, 1, C_LINE);
	fill(mid+half+6, y-5, THUMB_W/2-half-6, 1, C_LINE);
	text(mid-half, y-9, label, C_GOLD, -1);
	fill(PANEL_X-1, y-1, THUMB_W+2, 1, C_LINE);
	fill(PANEL_X-1, y+THUMB_H, THUMB_W+2, 1, C_LINE);
	fill(PANEL_X-1, y, 1, THUMB_H, C_LINE);
	fill(PANEL_X+THUMB_W, y, 1, THUMB_H, C_LINE);
	if (!thumbs_blit(slot, fb + y*W + PANEL_X, W)) {
		if (thumbs_loading()) {
			draw_crt_static(PANEL_X, y, slot);
		} else {
			const char *empty = slot ? "NO SNAP" : "NO TITLE";
			text(mid-(int)strlen(empty)*4, y+35, empty, C_LINE, -1);
		}
	}
}

static void scroll_arrow(int x, int y, int dir)
{
	for (int i=0; i<3; i++) fill(x+i, y+dir*i, 5-2*i, 1, C_GOLD);
}

static void pill(int x, int y, int w, int color)
{
	fill(x+2, y, w-4, 11, color);
	fill(x, y+2, w, 7, color);
	fill(x+1, y+1, w-2, 9, color);
}

static int sd_used_pct = 0;

static const char *sd_space(time_t now)
{
	static time_t checked;
	static char label[6];
	if (!sd_ok) { sd_used_pct = 0; return "NONE"; }
	if (!label[0] || now < checked || now - checked >= 60) {
		checked = now;
		struct statvfs st;
		if (statvfs("sd:/", &st)) { sd_used_pct = 0; return strcpy(label, "N/A"); }
		u64 bsz = st.f_frsize ? st.f_frsize : st.f_bsize;
		u64 total = (u64)st.f_blocks * bsz;
		u64 bytes = (u64)st.f_bavail * bsz;
		if (total > 0 && bytes <= total)
			sd_used_pct = (int)(((total - bytes) * 100ULL) / total);
		else
			sd_used_pct = 0;
		unsigned mb = bytes / 1000000;
		if (mb < 1000) snprintf(label, sizeof(label), "%uM", mb);
		else if (mb < 10000) snprintf(label, sizeof(label), "%u.%uG", mb/1000, mb/100%10);
		else if (mb < 1000000) snprintf(label, sizeof(label), "%uG", mb/1000);
		else strcpy(label, "1T+");
	}
	return label;
}

static void status_modules(void)
{
	time_t now = time(NULL);
	char clock_text[6] = "--:--";
	wiilink_clock(clock_text, now);

	if (tab == T_SYSTEM) {
		pill(120, 17, 56, C_SEL);
		text(124, 19, "SYSTEM", C_TEXT, -1);
	} else if (has_update_available()) {
		narrow_text(120, 20, rmode == &TVPal264Ds ? "288P" : "240P", C_DIM);
		pill(148, 17, 26, C_GREEN);
		narrow_text(152, 19, "UPD", C_BG);
	} else {
		text(130, 19, mode_name, C_DIM, 4);
	}

	wiilink_state_t link = wiilink_state();
	bool online = link == WL_STATE_ONLINE, busy = link == WL_STATE_CONNECTING;
	int ink = online ? C_GREEN : busy ? C_GOLD : C_DIM;
	if (online || busy) {
		for (int i=0; i<3; ++i)
			fill(180+i*3, 24-i*3, 2, 3+i*3, ink);
		text(191, 19, online ? "ON" : "..", ink, -1);
	} else {
		text(181, 19, "OFF", ink, -1);
	}
	fill(209, 18, 1, 9, C_LINE);
	/* Notched SD card and contacts. */
	fill(214, 19, 8, 8, sd_ok ? C_TEXT : C_RED);
	fill(216, 17, 6, 2, sd_ok ? C_TEXT : C_RED);
	for (int i=0; i<3; ++i) fill(216+i*2, 18, 1, 3, C_BAND);
	text(225, 19, sd_space(now), C_TEXT, 4);
	fill(260, 18, 1, 9, C_LINE);
	text_right(X1, 19, clock_text, C_GOLD);
}

static void key_hint(int x, int y, const char *key, const char *label, int color)
{
	int w = 8 * strlen(key) + 8;
	pill(x, y-2, w, color);
	for (int i=0; key[i]; ++i)
		glyph(x+4+i*8, y, key[i], C_BG, x, x+w);
	text(x+w+4, y, label, C_TEXT, -1);
}

static void action_bar(int y, const entry_t *item)
{
	bool system = tab == T_SYSTEM;
	if (!system && library >= 0) {
		const char rail[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
		int index = item ? rail_bucket(item->name[0]) : 0;
		int x = X0 + 8*index;
		text(X0, y, rail, C_DIM, index);
		fill(x+1, y-2, 10, 11, C_GOLD);
		glyph(x+2, y, rail[index], C_BG, x+1, x+11);
		text(x+13, y, rail+index+1, C_DIM, -1);
	} else if (!system) {
#ifndef FORWARDER
		const char *sig = rmode == &TVPal264Ds ? "288P" : "240P";
		const char *pad = active_pad == PAD_USB ? "USB" : active_pad == PAD_GC ? "GC" :
		                  active_pad == PAD_WII ? "WII" : "--";
#if !defined(GECKO_BOOT)
		const char *bk_btn = pad_lay[4] ? "A" : "B";
#else
		const char *bk_btn = "B";
#endif
		text(X0, y, sig, C_TEXT, -1);
		fill(50, y+2, 3, 3, C_GOLD);
		text(56, y, rmode == &TVPal264Ds ? "50HZ" : "60HZ", C_GOLD, -1);
		fill(92, y-1, 1, 9, C_LINE);
		text(108 - 4*(int)strlen(pad), y, pad, C_TEXT, -1);
		fill(124, y-1, 1, 9, C_LINE);
		int x = 129;
		fill(x+4, y, 2, 7, C_GOLD);
		fill(x+6, y+1, 2, 2, C_GOLD);
		fill(x, y+5, 5, 3, C_GOLD);
		fill(x+1, y+4, 3, 1, C_GOLD);
		bool playing = bgm_is_playing();
		text(x+(playing ? 12 : 10), y, playing ? "ON" : "OFF", C_TEXT, -1);
		fill(167, y-1, 1, 9, C_LINE);
		key_hint(173, y, bk_btn, "TITLE", C_GOLD);
		fill(238, y-1, 1, 9, C_LINE);
#else
		const char *signal = rmode == &TVPal264Ds ? "PAL 288P" :
		                     rmode == &TVEurgb60Hz240Ds ? "PAL 240P" :
		                     rmode == &TVMpal240Ds ? "PALM 240P" : "NTSC 240P";
		text(X0, y, signal, C_TEXT, -1);
		fill(94, y+2, 3, 3, C_GOLD);
		text(104, y, rmode == &TVPal264Ds ? "50HZ" : "60HZ", C_GOLD, -1);
		fill(144, y-1, 1, 9, C_LINE);
		const char *pad = active_pad == PAD_USB ? "USB" : active_pad == PAD_GC ? "GC" :
		                  active_pad == PAD_WII ? "WII" : "--";
		text(165-4*(int)strlen(pad), y, pad, C_TEXT, -1);
		fill(185, y-1, 1, 9, C_LINE);
		int x = 194;
		fill(x+4, y, 2, 7, C_GOLD);
		fill(x+6, y+1, 2, 2, C_GOLD);
		fill(x, y+5, 5, 3, C_GOLD);
		fill(x+1, y+4, 3, 1, C_GOLD);
		bool playing = bgm_is_playing();
		text(x+(playing ? 13 : 10), y, playing ? "ON" : "OFF", C_TEXT, -1);
		fill(232, y-1, 1, 9, C_LINE);
#endif
	} else {
		const char *signal = rmode == &TVPal264Ds ? "PAL 288P" :
		                     rmode == &TVEurgb60Hz240Ds ? "PAL 240P" :
		                     rmode == &TVMpal240Ds ? "PALM 240P" : "NTSC 240P";
		text(X0, y, signal, C_TEXT, -1);
		fill(94, y+2, 3, 3, C_GOLD);
		text(104, y, rmode == &TVPal264Ds ? "50HZ" : "60HZ", C_GOLD, -1);
		fill(144, y-1, 1, 9, C_LINE);
		const char *pad = active_pad == PAD_USB ? "USB" : active_pad == PAD_GC ? "GC" :
		                  active_pad == PAD_WII ? "WII" : "--";
		text(162-4*(int)strlen(pad), y, pad, C_TEXT, -1);
		fill(178, y-1, 1, 9, C_LINE);
		int x = 183;
		fill(x+4, y, 2, 7, C_GOLD);
		fill(x+6, y+1, 2, 2, C_GOLD);
		fill(x, y+5, 5, 3, C_GOLD);
		fill(x+1, y+4, 3, 1, C_GOLD);
		bool playing = bgm_is_playing();
		text(x+(playing ? 13 : 10), y, playing ? "ON" : "OFF", C_TEXT, -1);
		fill(221, y-1, 1, 9, C_LINE);
	}
	key_hint(X1 - (system ? 76 : 60), y, "SEL", system ? "GAMES" : "SYS",
	         (!system && has_update_available()) ? C_GREEN : C_GOLD);
}

static void draw_update_toast(int y, bool tate)
{
	int x0 = (tate ? TU0 : X0) + 2;
	int w = (tate ? (TU1 - TU0) : (X1 - X0)) - 4;
	const char *txt = tate ? bg_upd_notify.toast_tate : bg_upd_notify.toast_horiz;
	fill(x0, y - 2, w, 11, C_GREEN_BG);
	fill(x0, y - 2, 2, 11, C_GREEN);
	fill(x0 + w - 2, y - 2, 2, 11, C_GREEN);
	int tw = narrow_width(txt);
	int tx = x0 + (w - (tw + 8)) / 2;
	if (tx < x0 + 4) tx = x0 + 4;
	fill(tx, y + 2, 4, 4, C_GREEN);
	narrow_text(tx + 8, y, txt, C_SELTXT);
}

/* Five columns per capital, low bit at the top. Keep punctuation in the UI font. */
static const u8 narrow_caps[][5] = {
	{126,9,9,9,126}, {127,73,73,73,54}, {62,65,65,65,34}, {127,65,65,34,28},
	{127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122}, {127,8,8,8,127},
	{0,65,127,65,0}, {32,64,65,63,1}, {127,8,20,34,65}, {127,64,64,64,64},
	{127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62}, {127,9,9,9,6},
	{62,65,81,33,94}, {127,9,25,41,70}, {38,73,73,73,50}, {1,1,127,1,1},
	{63,64,64,64,63}, {31,32,64,32,31}, {127,32,24,32,127}, {99,20,8,20,99},
	{7,8,112,8,7}, {97,81,73,69,67}
};

static const u8 narrow_digits[][5] = {
	{62,65,65,65,62}, {0,66,127,64,0}, {98,81,73,73,70}, {34,65,73,73,54},
	{24,20,18,127,16}, {39,69,69,69,57}, {62,73,73,73,50}, {1,113,9,5,3},
	{54,73,73,73,54}, {38,73,73,73,62}
};

static int narrow_step(unsigned char ch)
{
	ch = (unsigned char)toupper(ch);
	if (ch == ' ') return 4;
	if (ch == '.' || ch == ',' || ch == ':' || ch == '!') return 3;
	if (ch == '-' || ch == '=' || ch == '/' || ch == '<' || ch == '>' || ch == '(' || ch == ')') return 5;
	return 6;
}

static int narrow_width(const char *s)
{
	int w = 0;
	for (; *s; s++) w += narrow_step((unsigned char)*s);
	return w > 0 ? w - 1 : 0;
}

static void narrow_text(int x, int y, const char *s, int c)
{
	for (; *s; s++) {
		unsigned char ch = (unsigned char)toupper((unsigned char)*s);
		const u8 *cols = NULL;
		int ncols = 5;
		static const u8 g_dash[4] = {8,8,8,8};
		static const u8 g_eq[4]   = {20,20,20,20};
		static const u8 g_sl[4]   = {64,48,12,3};
		static const u8 g_pl[5]   = {8,8,62,8,8};
		static const u8 g_amp[5]  = {54,73,85,34,80};
		static const u8 g_gt[4]   = {65,34,20,8};
		static const u8 g_lt[4]   = {8,20,34,65};
		static const u8 g_lp[4]   = {0,28,34,65};
		static const u8 g_rp[4]   = {65,34,28,0};
		static const u8 g_hash[5] = {20,62,20,62,20};
		if (ch >= 'A' && ch <= 'Z') cols = narrow_caps[ch - 'A'];
		else if (ch >= '0' && ch <= '9') cols = narrow_digits[ch - '0'];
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
		else if (ch == ':') { fill(x, y + 1, 1, 2, c); fill(x, y + 4, 1, 2, c); }
		else if (ch == '.') { fill(x, y + 5, 2, 2, c); }
		else if (ch == ',') { fill(x, y + 5, 2, 2, c); fill(x, y + 7, 1, 1, c); }
		else if (ch == '!') { fill(x, y, 2, 4, c); fill(x, y + 5, 2, 2, c); }
		if (cols) {
			for (int i = 0; i < ncols; i++)
				for (int j = 0; j < 7; j++)
					if (cols[i] & (1 << j)) fill(x + i, y + j, 1, 1, c);
		}
		x += narrow_step(ch);
	}
}

static void narrow_right(int xr, int y, const char *s, int c)
{
	narrow_text(xr - narrow_width(s), y, s, c);
}

static void narrow_center_in(int x0, int w, int y, const char *s, int c)
{
	narrow_text(x0 + (w - narrow_width(s)) / 2, y, s, c);
}

static void draw_tri_left(int x, int y, int c)
{
	fill(x + 2, y,     1, 5, c);
	fill(x + 1, y + 1, 1, 3, c);
	fill(x,     y + 2, 1, 1, c);
}

static void draw_tri_right(int x, int y, int c)
{
	fill(x,     y,     1, 5, c);
	fill(x + 1, y + 1, 1, 3, c);
	fill(x + 2, y + 2, 1, 1, c);
}

static void draw_lock_icon(int x, int y, int c, int hole_bg, bool unlocked)
{
	/* 7x8 crisp pixel padlock */
	fill(x + 2, y,     3, 1, c);
	fill(x + 1, y + 1, 1, 2, c);
	fill(x + 5, y + 1, 1, unlocked ? 1 : 2, c);
	fill(x,     y + 3, 7, 5, c);
	fill(x + 3, y + 4, 1, 3, hole_bg);
}

static void draw_lock_icon_big(int x, int y, int c, int hole_bg, bool unlocked)
{
	/* 11x13 bold pixel padlock for inspector & PIN modal */
	fill(x + 3, y,     5, 2, c);
	fill(x + 2, y + 1, 2, 4, c);
	fill(x + 7, y + 1, 2, unlocked ? 2 : 4, c);
	fill(x,     y + 5, 11, 8, c);
	fill(x + 4, y + 7, 3, 2, hole_bg);
	fill(x + 5, y + 9, 1, 2, hole_bg);
}

static void draw_reboot_icon(int x, int y, int c)
{
	/* 7x7 circular arrow */
	fill(x + 2, y,     3, 1, c);
	fill(x + 1, y + 1, 1, 1, c);
	fill(x + 5, y + 1, 2, 1, c);
	fill(x + 6, y,     1, 2, c);
	fill(x,     y + 2, 1, 3, c);
	fill(x + 6, y + 4, 1, 1, c);
	fill(x + 1, y + 5, 1, 1, c);
	fill(x + 5, y + 5, 1, 1, c);
	fill(x + 2, y + 6, 3, 1, c);
}

static void draw_power_icon(int x, int y, int c)
{
	/* 7x7 IEC power symbol */
	fill(x + 3, y,     1, 4, c);
	fill(x + 1, y + 1, 1, 1, c);
	fill(x + 5, y + 1, 1, 1, c);
	fill(x,     y + 2, 1, 3, c);
	fill(x + 6, y + 2, 1, 3, c);
	fill(x + 1, y + 5, 1, 1, c);
	fill(x + 5, y + 5, 1, 1, c);
	fill(x + 2, y + 6, 3, 1, c);
}

static void draw_power_icon_big(int x, int y, int c)
{
	/* 13x13 bold IEC power symbol for Safety card */
	fill(x + 5, y,      3, 7, c);
	fill(x + 2, y + 2,  2, 2, c);
	fill(x + 9, y + 2,  2, 2, c);
	fill(x,     y + 4,  2, 5, c);
	fill(x + 11,y + 4,  2, 5, c);
	fill(x + 1, y + 9,  2, 2, c);
	fill(x + 10,y + 9,  2, 2, c);
	fill(x + 3, y + 11, 7, 2, c);
}

static void draw_card_frame(int x, int y, int w, int h, const char *title, int border_c, int title_c)
{
	fill(x + 1, y + 1, w - 2, h - 2, C_CARD);
	fill(x, y + h - 1, w, 1, border_c);
	fill(x, y, 1, h, border_c);
	fill(x + w - 1, y, 1, h, border_c);
	int tw = narrow_width(title);
	int tx = x + (w - tw) / 2;
	if (tx > x + 4) fill(x, y, tx - x - 4, 1, border_c);
	int rx = tx + tw + 4;
	if (rx < x + w) fill(rx, y, (x + w) - rx, 1, border_c);
	narrow_text(tx, y - 3, title, title_c);
}

static int system_row_section(int action)
{
	if (action == A_WIIMENU || action == A_HBC) return 1;
	if (action == A_REBOOT || action == A_POWEROFF) return 2;
	return 0;
}

static void draw_system_deck(bool tate)
{
	list_t *l = &lists[T_SYSTEM];
	if (l->sel >= l->n) l->sel = l->n ? l->n - 1 : 0;
	const entry_t *item = l->n ? &l->e[l->sel] : NULL;
	bool ab_swap = false;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	ab_swap = pad_lay[4] != 0;
#endif
	const char *ok_btn = ab_swap ? "B" : "A";
	const char *bk_btn = ab_swap ? "A" : "B";

	/* ---- Grouped SETTINGS / CONSOLE / POWER list ---- */
	const int lx0 = tate ? TU0 : X0;
	const int lx1 = tate ? TU1 : 192;
	const int lw  = lx1 - lx0;
	const int xr  = lx1 - 4;
	const int rule_y = tate ? 192 : 193;
	const int sec_gap = tate ? 1 : 3;
	static const char *const sec_names[3] = { "SETTINGS", "CONSOLE", "POWER" };
	static const int sec_colors[3] = { C_GOLD, C_GOLD, C_ORANGE };
	int cur_sec = -1;
	int y = tate ? 35 : 33;
	for (int i = 0; i < l->n; i++) {
		const entry_t *e = &l->e[i];
		int sec = system_row_section(e->action);
		if (sec != cur_sec) {
			if (cur_sec >= 0) y += sec_gap;
			cur_sec = sec;
			narrow_text(lx0, y, sec_names[sec], sec_colors[sec]);
			int hx = lx0 + narrow_width(sec_names[sec]) + 5;
			fill(hx, y + 3, lx1 - hx, 1, C_SUBLINE);
			y += 9;
		}
		bool sel = (i == l->sel);
		bool is_poweroff = (e->action == A_POWEROFF);
		bool is_reboot = (e->action == A_REBOOT);
		bool is_armed = (power_arm_action == e->action && power_arm_timer > 0);
		int pitch = 9;
		int hl_y = y - 2;
		int hl_bg = C_BG;
		if (sel) {
			hl_bg = is_poweroff ? C_SELRED : C_SEL;
			fill(lx0, hl_y, 2, pitch, is_poweroff ? C_RED : C_GOLD);
			fill(lx0 + 2, hl_y, lw - 2, pitch, hl_bg);
		}
		bool upd_avail = (e->action == A_UPDATE && has_update_available());
		int name_c = sel ? C_SELTXT : (upd_avail ? C_GOLD : C_TEXT);
		if (e->action==A_ART || e->action==A_ENGINES || upd_avail) narrow_text(lx0+5,y,e->name,name_c);
		else text(lx0 + 5, y, e->name, name_c, 18);

		/* Right-aligned crisp values, LEDs, arrows, or icons */
		if (e->action == A_MUSIC) {
			const char *v = music ? "ON" : "OFF";
			int vc = sel ? C_SELTXT : (music ? C_GREEN : C_DIM);
			if (sel) {
				draw_tri_right(xr - 3, y + 1, C_GOLD);
				text_right(xr - 6, y, v, vc);
				int vx = xr - 6 - (int)strlen(v) * 8;
				draw_tri_left(vx - 5, y + 1, C_GOLD);
			} else {
				text_right(xr, y, v, vc);
				int vx = xr - (int)strlen(v) * 8;
				fill(vx - 6, y + 2, 3, 3, music ? C_GREEN : C_SUBLINE);
			}
		} else if (e->action == A_PADLAYOUT) {
			text_right(xr, y, ">", sel ? C_SELTXT : C_GOLD);
		} else if (e->action == A_TRIGGER) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
			const char *v = pad_lay[3] == 1 ? "MODE" : pad_lay[3] == 2 ? "L3+R3" : "BOTH";
#else
			const char *v = "BOTH";
#endif
			if (sel) {
				draw_tri_right(xr - 3, y + 1, C_GOLD);
				text_right(xr - 6, y, v, C_SELTXT);
				int vx = xr - 6 - (int)strlen(v) * 8;
				draw_tri_left(vx - 5, y + 1, C_GOLD);
			} else {
				text_right(xr, y, v, C_GOLD);
			}
		} else if (e->action == A_MENUSWAP) {
			const char *v = ab_swap ? "B=OK" : "A=OK";
			if (sel) {
				draw_tri_right(xr - 3, y + 1, C_GOLD);
				text_right(xr - 6, y, v, C_SELTXT);
				int vx = xr - 6 - (int)strlen(v) * 8;
				draw_tri_left(vx - 5, y + 1, C_GOLD);
			} else {
				text_right(xr, y, v, C_GOLD);
			}
		} else if (e->action == A_WIILINK) {
			wiilink_state_t st = wiilink_state();
			const char *v = st == WL_STATE_ONLINE ? "ON" : st == WL_STATE_CONNECTING ? ".." : "OFF";
			int dot_c = st == WL_STATE_ONLINE ? C_GREEN : st == WL_STATE_CONNECTING ? C_GOLD : C_SUBLINE;
			int vc = sel ? C_SELTXT : (st == WL_STATE_ONLINE ? C_GREEN : st == WL_STATE_CONNECTING ? C_GOLD : C_DIM);
			text_right(xr, y, v, vc);
			int vx = xr - (int)strlen(v) * 8;
			fill(vx - 6, y + 2, 3, 3, dot_c);
		} else if (upd_avail) {
			const char *uv = bg_upd_notify.version_str;
			int vc = sel ? C_SELTXT : C_GREEN;
			narrow_right(xr, y, uv, vc);
			int vx = xr - narrow_width(uv);
			fill(vx - 6, y + 2, 3, 3, C_GREEN);
		} else if (e->action == A_CHANGEPIN) {
			text_right(xr, y, ">", sel ? C_SELTXT : C_GOLD);
			narrow_right(xr - 11, y + 1, pin_store.custom ? "SET" : "DEF", sel ? C_GOLD : C_DIM);
		} else if (e->action == A_WIIMENU || e->action == A_HBC) {
			text_right(xr, y, ">", sel ? C_SELTXT : C_GOLD);
			draw_lock_icon(xr - 18, y, sel ? C_GOLD : C_LINE, hl_bg, false);
		} else if (is_reboot) {
			if (is_armed) narrow_right(xr - 11, y + 1, "ARMED", C_ORANGE);
			draw_reboot_icon(xr - 7, y, sel ? C_SELTXT : C_ORANGE);
		} else if (is_poweroff) {
			if (is_armed) narrow_right(xr - 11, y + 1, "ARMED", C_RED);
			draw_power_icon(xr - 7, y, sel ? C_SELTXT : C_RED);
		}
		y += pitch;
	}

	/* List bottom rule, hint, and counter */
	fill(lx0, rule_y, lw, 1, C_LINE);
	if (item) {
		int hy = rule_y + (tate ? 3 : 5);
		char cnt[16];
		snprintf(cnt, sizeof(cnt), "%d/%d", l->sel + 1, l->n);
		text_right(lx1, hy, cnt, C_DIM);

		char hint[32];
		bool is_armed = (power_arm_action == item->action && power_arm_timer > 0);
		switch (item->action) {
		case A_MUSIC:     snprintf(hint, sizeof(hint), "OR %s TOGGLE MUSIC", ok_btn); break;
		case A_PADLAYOUT: snprintf(hint, sizeof(hint), "%s EDIT USB MAP", ok_btn); break;
		case A_TRIGGER:   snprintf(hint, sizeof(hint), "OR %s CYCLE TRIGGER", ok_btn); break;
		case A_MENUSWAP:  snprintf(hint, sizeof(hint), "OR %s SWAP OK/BACK", ok_btn); break;
		case A_WIILINK:   snprintf(hint, sizeof(hint), "%s TOGGLE WIILINK", ok_btn); break;
		case A_UPDATE:
			if (has_update_available())
				snprintf(hint, sizeof(hint), "%s INSTALL %s", ok_btn, bg_upd_notify.version_str);
			else
				snprintf(hint, sizeof(hint), "%s CHECK GITHUB", ok_btn);
			break;
		case A_CHANGEPIN: snprintf(hint, sizeof(hint), "%s CHANGE 4-DIGIT PIN", ok_btn); break;
		case A_WIIMENU:   snprintf(hint, sizeof(hint), "%s PIN FOR WII MENU", ok_btn); break;
		case A_HBC:       snprintf(hint, sizeof(hint), "%s PIN FOR HOMEBREW", ok_btn); break;
		case A_REBOOT:    snprintf(hint, sizeof(hint), is_armed ? "%s CONFIRM REBOOT" : "%s ARM HOT REBOOT", ok_btn); break;
		case A_POWEROFF:  snprintf(hint, sizeof(hint), is_armed ? "%s CONFIRM SHUTDOWN" : "%s ARM SHUTDOWN", ok_btn); break;
		default:          snprintf(hint, sizeof(hint), "%s SELECT", ok_btn); break;
		}
		int hx = lx0;
		if (item->action == A_MUSIC || item->action == A_TRIGGER || item->action == A_MENUSWAP) {
			draw_tri_left(hx, hy + 1, C_GOLD);
			draw_tri_right(hx + 5, hy + 1, C_GOLD);
			hx += 11;
		}
		narrow_text(hx, hy, hint, is_armed ? C_ORANGE : C_DIM);
	}

	/* ---- Card 1: SYSTEM hardware telemetry ---- */
	const int tx = tate ? TU0 : 199;
	const int ty = tate ? 207 : 37;
	const int cw = tate ? 102 : 105;
	draw_card_frame(tx, ty, cw, 80, "SYSTEM", C_LINE, C_GOLD);
	narrow_text(tx + 5, ty + 9, "SCANLINE", C_GOLD);
	narrow_right(tx + cw - 4, ty + 9, "V" VERSION, C_DIM);
	fill(tx + 5, ty + 19, cw - 10, 1, C_SUBLINE);

	const char *short_mode = rmode == &TVPal264Ds ? "288P PAL" :
	                         rmode == &TVEurgb60Hz240Ds ? "240P PAL60" :
	                         rmode == &TVMpal240Ds ? "240P PALM" : "240P NTSC";
	bool df_off = (rmode->viTVMode & VI_NON_INTERLACE) != 0;
	narrow_text(tx + 5, ty + 23, short_mode, C_TEXT);
	narrow_right(tx + cw - 5, ty + 23, df_off ? "DF:OFF" : "DF:ON", df_off ? C_GREEN : C_RED);

	char ios_s[12];
	snprintf(ios_s, sizeof(ios_s), "IOS%d", IOS_GetVersion());
	narrow_text(tx + 5, ty + 34, ios_s, C_DIM);
	char pad_s[24];
	int nusb = usbpad_count();
	if (nusb > 0) snprintf(pad_s, sizeof(pad_s), "USB PAD %dP", nusb > 4 ? 4 : nusb);
	else if (active_pad == PAD_GC) strcpy(pad_s, "GC PAD");
	else if (active_pad == PAD_WII) strcpy(pad_s, "WIIMOTE");
	else strcpy(pad_s, "NO PAD");
	narrow_right(tx + cw - 5, ty + 34, pad_s, C_TEXT);

	wiilink_state_t wl = wiilink_state();
	int wl_dot = wl == WL_STATE_ONLINE ? C_GREEN : wl == WL_STATE_CONNECTING ? C_GOLD : C_SUBLINE;
	fill(tx + 5, ty + 47, 3, 3, wl_dot);
	const char *ip = wiilink_ip_str();
	const char *wl_txt = (wl == WL_STATE_ONLINE && ip[0]) ? ip :
	                     wl == WL_STATE_CONNECTING ? "CONNECTING.." :
	                     wl == WL_STATE_NO_KEY ? "NO KEY" :
	                     wl == WL_STATE_DISABLED ? "DISABLED" : "OFFLINE";
	narrow_text(tx + 11, ty + 45, wl_txt, wl == WL_STATE_ONLINE ? C_TEXT : C_DIM);

	time_t now = time(NULL);
	narrow_text(tx + 5, ty + 57, "SD FREE", C_DIM);
	narrow_right(tx + cw - 5, ty + 57, sd_space(now), sd_ok ? C_GOLD : C_RED);
	/* SD usage bar */
	int bx = tx + 5, by = ty + 68, bw = cw - 10, bh = 6;
	fill(bx, by, bw, 1, C_SUBLINE);
	fill(bx, by + bh - 1, bw, 1, C_SUBLINE);
	fill(bx, by, 1, bh, C_SUBLINE);
	fill(bx + bw - 1, by, 1, bh, C_SUBLINE);
	fill(bx + 1, by + 1, bw - 2, bh - 2, C_MODAL);
	if (sd_ok) {
		int fill_w = ((bw - 2) * sd_used_pct) / 100;
		if (fill_w < 2 && sd_used_pct > 0) fill_w = 2;
		if (fill_w > bw - 2) fill_w = bw - 2;
		fill(bx + 1, by + 1, fill_w, bh - 2, sd_used_pct >= 90 ? C_ORANGE : C_GOLD);
	}

	/* ---- Card 2: Context Inspector ---- */
	const int cx = tate ? (TU0 + cw + 4) : 199;
	const int cy = tate ? 207 : 127;
	int act = item ? item->action : A_MUSIC;
	bool armed = item && (power_arm_action == item->action && power_arm_timer > 0);
	int bcol = C_LINE, tcol = C_GOLD;
	const char *ctitle = "SYSTEM";
	if (act == A_MUSIC)          ctitle = "AUDIO";
	else if (act == A_PADLAYOUT) ctitle = "USB MAP";
	else if (act == A_TRIGGER)   ctitle = "TRIGGER";
	else if (act == A_MENUSWAP)  ctitle = "NAV";
	else if (act == A_UPDATE)    { ctitle = "UPDATES"; if (has_update_available()) bcol = C_GREEN; }
	else if (act == A_ENGINES)   ctitle = "ENGINES";
	else if (act == A_ART)       ctitle = "THUMBNAILS";
	else if (act == A_WIILINK)   ctitle = "WIILINK";
	else if (act == A_CHANGEPIN || act == A_WIIMENU || act == A_HBC) ctitle = "SECURITY";
	else if (act == A_REBOOT)   { ctitle = "SAFETY"; if (armed) bcol = C_ORANGE; }
	else if (act == A_POWEROFF) { ctitle = "SAFETY"; bcol = C_RED; }

	draw_card_frame(cx, cy, cw, 80, ctitle, bcol, tcol);

	char bmsg[24];
	if (act == A_PADLAYOUT) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		narrow_text(cx + 5, cy + 10, "2-BTN", C_DIM);
		narrow_right(cx + cw - 5, cy + 10, pad_lay[0] ? "A=A X=B" : "B=A A=B", C_TEXT);
		narrow_text(cx + 5, cy + 22, "GENESIS", C_DIM);
		narrow_right(cx + cw - 5, cy + 22, pad_lay[1] ? "A-B-X" : "X-A-B", C_TEXT);
		narrow_text(cx + 5, cy + 34, "4-BTN", C_DIM);
		narrow_right(cx + cw - 5, cy + 34, pad_lay[2] ? "XBOX" : "PHYSICAL", C_TEXT);
#endif
		fill(cx + 5, cy + 46, cw - 10, 1, C_SUBLINE);
		narrow_center_in(cx, cw, cy + 52, sd_ok ? "SAVED TO SD" : "NO SD CARD", sd_ok ? C_GREEN : C_RED);
		int px = cx + (cw - 60) / 2;
		fill(px, cy + 63, 11, 11, C_GOLD);
		narrow_text(px + 3, cy + 65, ok_btn, C_BG);
		narrow_text(px + 15, cy + 65, "EDIT MAP", C_TEXT);
	} else if (act == A_TRIGGER) {
		int trig = 0;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		trig = pad_lay[3];
#endif
		int p1_c = (trig == 0 || trig == 1) ? C_SEL : C_BAND;
		int p2_c = (trig == 0 || trig == 2) ? C_SEL : C_BAND;
		int p1_t = (trig == 0 || trig == 1) ? C_SELTXT : C_DIM;
		int p2_t = (trig == 0 || trig == 2) ? C_SELTXT : C_DIM;
		int px = cx + (cw - 77) / 2;
		fill(px, cy + 11, 30, 11, p1_c);
		narrow_center_in(px, 30, cy + 13, "MODE", p1_t);
		narrow_text(px + 33, cy + 13, "+", C_GOLD);
		fill(px + 41, cy + 11, 36, 11, p2_c);
		narrow_center_in(px + 41, 36, cy + 13, "L3+R3", p2_t);
		narrow_center_in(cx, cw, cy + 28, trig == 1 ? "MODE ONLY" : trig == 2 ? "L3+R3 ONLY" : "BOTH ACTIVE", C_GOLD);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		narrow_center_in(cx, cw, cy + 46, "OPENS IN-GAME", C_DIM);
		narrow_center_in(cx, cw, cy + 56, "PAUSE OVERLAY", C_DIM);
		int ax = cx + (cw - 59) / 2;
		draw_tri_left(ax, cy + 68, C_GOLD);
		draw_tri_right(ax + 5, cy + 68, C_GOLD);
		narrow_text(ax + 12, cy + 67, "TO CYCLE", C_GOLD);
	} else if (act == A_MUSIC) {
		int nx = cx + cw / 2 - 4;
		fill(nx + 4, cy + 12, 2, 9, music ? C_GOLD : C_DIM);
		fill(nx + 6, cy + 13, 3, 2, music ? C_GOLD : C_DIM);
		fill(nx, cy + 19, 6, 4, music ? C_GOLD : C_DIM);
		fill(nx + 1, cy + 18, 4, 1, music ? C_GOLD : C_DIM);
		narrow_center_in(cx, cw, cy + 28, music ? "BGM ACTIVE" : "BGM MUTED", music ? C_GREEN : C_DIM);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		narrow_center_in(cx, cw, cy + 47, "32KHZ STEREO", C_DIM);
		narrow_center_in(cx, cw, cy + 57, "SD MENU MUSIC", C_DIM);
		int ax = cx + (cw - 65) / 2;
		draw_tri_left(ax, cy + 69, C_GOLD);
		draw_tri_right(ax + 5, cy + 69, C_GOLD);
		narrow_text(ax + 12, cy + 68, "TO TOGGLE", C_GOLD);
	} else if (act == A_MENUSWAP) {
		narrow_text(cx + 5, cy + 12, "CONFIRM", C_DIM);
		narrow_right(cx + cw - 5, cy + 12, ab_swap ? "B BTN" : "A BTN", C_GOLD);
		narrow_text(cx + 5, cy + 24, "BACK", C_DIM);
		narrow_right(cx + cw - 5, cy + 24, ab_swap ? "A BTN" : "B BTN", C_TEXT);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		narrow_center_in(cx, cw, cy + 47, ab_swap ? "NINTENDO STYLE" : "XBOX STYLE", C_GOLD);
		narrow_center_in(cx, cw, cy + 57, "MENUS ONLY", C_DIM);
		int ax = cx + (cw - 53) / 2;
		draw_tri_left(ax, cy + 69, C_GOLD);
		draw_tri_right(ax + 5, cy + 69, C_GOLD);
		narrow_text(ax + 12, cy + 68, "TO SWAP", C_GOLD);
	} else if (act == A_UPDATE) {
		if (has_update_available()) {
			narrow_center_in(cx, cw, cy + 11, "UPDATE READY", C_GREEN);
			snprintf(bmsg, sizeof(bmsg), "NEW: %s", bg_upd_notify.version_str);
			narrow_center_in(cx, cw, cy + 24, bmsg, C_GOLD);
			fill(cx + 5, cy + 38, cw - 10, 1, C_SUBLINE);
			narrow_center_in(cx, cw, cy + 45, "SIGNED P-256", C_TEXT);
			narrow_center_in(cx, cw, cy + 55, "GITHUB HTTPS", C_DIM);
			snprintf(bmsg, sizeof(bmsg), "%s INSTALL NOW", ok_btn);
			narrow_center_in(cx, cw, cy + 67, bmsg, C_GREEN);
		} else {
			narrow_center_in(cx, cw, cy + 15, "V" VERSION, C_GREEN);
			narrow_center_in(cx, cw, cy + 34, "GITHUB", C_TEXT);
			narrow_center_in(cx, cw, cy + 47, "SIGNED ONLY", C_DIM);
			narrow_center_in(cx, cw, cy + 65, "CHECK NOW", C_GOLD);
		}
	} else if (act == A_ENGINES) {
		narrow_center_in(cx, cw, cy + 15, "GITHUB+LIBR", C_GREEN);
		narrow_center_in(cx, cw, cy + 34, "TLS + VERIFY", C_TEXT);
		narrow_center_in(cx, cw, cy + 47, "NO GAMES/BIOS", C_DIM);
		narrow_center_in(cx, cw, cy + 65, "INSTALL ALL", C_GOLD);
	} else if (act == A_ART) {
        narrow_center_in(cx,cw,cy+17,"TITLE + SNAP",C_GREEN);
        narrow_center_in(cx,cw,cy+34,"LIBRETRO",C_TEXT);
        narrow_center_in(cx,cw,cy+47,"HTTPS",C_DIM);
        narrow_center_in(cx,cw,cy+65,"SAVE TO SD",C_GOLD);
    } else if (act == A_WIILINK) {
		const char *st_s = wl == WL_STATE_ONLINE ? "ONLINE :24025" :
		                   wl == WL_STATE_CONNECTING ? "CONNECTING.." :
		                   wl == WL_STATE_NO_KEY ? "NO KEY ON SD" :
		                   wl == WL_STATE_DISABLED ? "DISABLED" : "OFFLINE";
		narrow_center_in(cx, cw, cy + 14, st_s, wl == WL_STATE_ONLINE ? C_GREEN : wl == WL_STATE_CONNECTING ? C_GOLD : C_DIM);
		narrow_center_in(cx, cw, cy + 26, wl == WL_STATE_ONLINE ? "SHA-256 AUTH" : "LAN SD BRIDGE", C_TEXT);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		narrow_center_in(cx, cw, cy + 47, "WIRELESS SYNC", C_DIM);
		narrow_center_in(cx, cw, cy + 57, "AUTO-DISCOVERY", C_DIM);
		snprintf(bmsg, sizeof(bmsg), "%s %s", ok_btn, wl == WL_STATE_ONLINE ? "DISABLE" : "CONNECT");
		narrow_center_in(cx, cw, cy + 68, bmsg, C_GOLD);
	} else if (act == A_CHANGEPIN || act == A_WIIMENU || act == A_HBC) {
		draw_lock_icon_big(cx + (cw - 11) / 2, cy + 10, C_GOLD, C_CARD, false);
		const char *line1 = act == A_CHANGEPIN ? "4-DIGIT PIN" :
		                    act == A_WIIMENU ? "WII SYSTEM MENU" : "HOMEBREW CH.";
		narrow_center_in(cx, cw, cy + 28, line1, C_TEXT);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		if (act == A_CHANGEPIN) {
			narrow_center_in(cx, cw, cy + 47, pin_store.custom ? "CUSTOM PIN SET" : "DEFAULT PIN", pin_store.custom ? C_GREEN : C_GOLD);
			narrow_center_in(cx, cw, cy + 57, "SAVED ON SD", C_DIM);
			snprintf(bmsg, sizeof(bmsg), "TAP %s TO EDIT", ok_btn);
			narrow_center_in(cx, cw, cy + 68, bmsg, C_GOLD);
		} else {
			int lsecs = pin_guard_lockout_secs(&pin_guard);
			if (lsecs > 0) {
				snprintf(bmsg, sizeof(bmsg), "LOCKED %dS", lsecs);
				narrow_center_in(cx, cw, cy + 47, bmsg, C_RED);
				narrow_center_in(cx, cw, cy + 57, "WAIT COOLDOWN", C_DIM);
			} else {
				narrow_center_in(cx, cw, cy + 47, "PIN PROTECTED", C_GOLD);
				narrow_center_in(cx, cw, cy + 57, "LOCKS EXIT ROUTE", C_DIM);
			}
			snprintf(bmsg, sizeof(bmsg), "%s ENTER PIN", ok_btn);
			narrow_center_in(cx, cw, cy + 68, bmsg, C_TEXT);
		}
	} else if (act == A_REBOOT) {
		draw_reboot_icon(cx + (cw - 7) / 2, cy + 13, C_ORANGE);
		narrow_center_in(cx, cw, cy + 28, "HOT REBOOT WII", C_TEXT);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		if (armed) {
			narrow_center_in(cx, cw, cy + 46, "REBOOT ARMED", C_ORANGE);
			snprintf(bmsg, sizeof(bmsg), "TAP %s NOW", ok_btn);
			narrow_center_in(cx, cw, cy + 56, bmsg, C_GOLD);
			snprintf(bmsg, sizeof(bmsg), "%s TO CANCEL", bk_btn);
			narrow_center_in(cx, cw, cy + 67, bmsg, C_DIM);
		} else {
			narrow_center_in(cx, cw, cy + 46, "SAVES STATE &", C_DIM);
			narrow_center_in(cx, cw, cy + 56, "RELOADS SYSTEM", C_DIM);
			snprintf(bmsg, sizeof(bmsg), "TAP %s TWICE", ok_btn);
			narrow_center_in(cx, cw, cy + 67, bmsg, C_ORANGE);
		}
	} else if (act == A_POWEROFF) {
		draw_power_icon_big(cx + (cw - 13) / 2, cy + 10, C_RED);
		narrow_center_in(cx, cw, cy + 28, "POWER OFF WII", C_TEXT);
		fill(cx + 5, cy + 40, cw - 10, 1, C_SUBLINE);
		if (armed) {
			narrow_center_in(cx, cw, cy + 46, "SHUTDOWN ARMED", C_RED);
			snprintf(bmsg, sizeof(bmsg), "TAP %s NOW", ok_btn);
			narrow_center_in(cx, cw, cy + 56, bmsg, C_GOLD);
			snprintf(bmsg, sizeof(bmsg), "%s TO CANCEL", bk_btn);
			narrow_center_in(cx, cw, cy + 67, bmsg, C_DIM);
		} else {
			narrow_center_in(cx, cw, cy + 46, "SAVES STATE &", C_DIM);
			narrow_center_in(cx, cw, cy + 56, "UNMOUNTS SD", C_DIM);
			snprintf(bmsg, sizeof(bmsg), "TAP %s TWICE", ok_btn);
			narrow_center_in(cx, cw, cy + 67, bmsg, C_ORANGE);
		}
	}
}

static int detail_step(unsigned char ch)
{
	ch = toupper(ch);
	if (ch == ' ' || ch == '.') return 3;
	return ch >= 'A' && ch <= 'Z' ? 6 : 8;
}

static void compact_detail(int y, const char *s, int width)
{
	/* Cycle whole words when even the narrow font cannot fit the entire title. */
	static unsigned start;
	static char previous[256];
	if (strcmp(previous, s)) {
		snprintf(previous, sizeof(previous), "%s", s);
		start = static_frame;
	}
	unsigned page = (static_frame-start)/150;
	const char *first = s, *end;
	for (;;) {
		int used = 0;
		const char *space = NULL;
		for (end = s; *end && used+detail_step(*end) <= width; ++end) {
			if (*end == ' ') space = end;
			used += detail_step(*end);
		}
		if (*end && *end != ' ' && space && space > s) end = space;
		if (!page) break;
		--page;
		s = end;
		while (*s == ' ') ++s;
		if (!*s) {
			start = static_frame;
			s = first;
			page = 0;
		}
	}
	int x0 = rot90 ? TU0 : X0;
	int x = x0;
	for (; s < end; ++s) {
		int ch = toupper((unsigned char)*s);
		if (ch >= 'A' && ch <= 'Z') {
			for (int i=0; i<5; ++i)
				for (int j=0; j<7; ++j)
					if (narrow_caps[ch-'A'][i] & (1<<j))
						fill(x+i, y+j, 1, 1, C_DIM);
		} else if (ch == '.') fill(x, y+5, 2, 2, C_DIM);
		else glyph(x, y, ch, C_DIM, x0, x0+width);
		x += detail_step(ch);
	}
}

static void preview_tate(int slot, int u0, int v0)
{
	const char *label = slot ? "SNAP" : "TITLE";
	int mid = u0 + TATE_THUMB_W / 2, half = (int)strlen(label) * 4;
	fill(u0, v0 - 5, TATE_THUMB_W / 2 - half - 4, 1, C_LINE);
	fill(mid + half + 4, v0 - 5, TATE_THUMB_W / 2 - half - 4, 1, C_LINE);
	text(mid - half, v0 - 9, label, C_GOLD, -1);
	fill(u0 - 1, v0 - 1, TATE_THUMB_W + 2, 1, C_LINE);
	fill(u0 - 1, v0 + THUMB_H, TATE_THUMB_W + 2, 1, C_LINE);
	fill(u0 - 1, v0, 1, THUMB_H, C_LINE);
	fill(u0 + TATE_THUMB_W, v0, 1, THUMB_H, C_LINE);
	if (!thumbs_blit_tate(slot, fb, u0, v0)) {
		if (thumbs_loading()) {
			draw_crt_static(u0, v0, slot);
		} else {
			const char *empty = slot ? "NO SNAP" : "NO TITLE";
			text(mid - (int)strlen(empty) * 4, v0 + 35, empty, C_LINE, -1);
		}
	}
}

static void narrow_key_hint(int x, int y, const char *key, const char *label, int color)
{
	int w = narrow_width(key) + 4;
	pill(x, y - 2, w, color);
	narrow_text(x + 2, y, key, C_BG);
	narrow_text(x + w + 3, y, label, C_TEXT);
}

static void tate_system_footer(int fy)
{
	const char *sig = rmode == &TVPal264Ds ? "288P" : "240P";
	narrow_text(TU0, fy, sig, C_TEXT);
	fill(41, fy + 2, 3, 3, C_GOLD);
	narrow_text(46, fy, rmode == &TVPal264Ds ? "50HZ" : "60HZ", C_GOLD);
	fill(72, fy - 1, 1, 9, C_LINE);
	const char *pad = active_pad == PAD_USB ? "USB" : active_pad == PAD_GC ? "GC" :
	                  active_pad == PAD_WII ? "WII" : "--";
	narrow_center_in(74, 24, fy, pad, C_TEXT);
	fill(99, fy - 1, 1, 9, C_LINE);
	int x = 103;
	fill(x + 4, fy, 2, 7, C_GOLD);
	fill(x + 6, fy + 1, 2, 2, C_GOLD);
	fill(x, fy + 5, 5, 3, C_GOLD);
	fill(x + 1, fy + 4, 3, 1, C_GOLD);
	bool playing = bgm_is_playing();
	narrow_text(x + 11, fy, playing ? "ON" : "OFF", C_TEXT);
	fill(139, fy - 1, 1, 9, C_LINE);
	key_hint(TU1 - 76, fy, "SEL", "GAMES", C_GOLD);
}

static void draw_tate(void)
{
	rot90 = true;
	fill(0, 0, TW, TH, C_BG);

	/* Polybar header band on the 240x320 TATE portrait grid (16px CRT safe). */
	fill(0, 15, TW, 15, C_BAND);
	fill(TU0 + 7,  17, 12, 12, C_TEXT);
	fill(TU0 + 6,  18, 14, 10, C_TEXT);
	fill(TU0 + 8,  19, 10,  8, C_BG);
	fill(TU0,      19,  5,  2, C_GOLD);
	fill(TU0 + 1,  22,  4,  2, C_ORANGE);
	fill(TU0 + 2,  25,  3,  2, C_RED);
	fill(TU0 + 10, 19,  6,  2, C_GOLD);
	fill(TU0 + 9,  22,  8,  2, C_ORANGE);
	fill(TU0 + 10, 25,  6,  2, C_RED);
	if (tab == T_SYSTEM) {
		pill(TU0 + 22, 17, 54, C_SEL);
		text(TU0 + 25, 19, "SYSTEM", C_TEXT, -1);
	} else {
		text(TU0 + 22, 19, "SCANLINE", C_GOLD, -1);
	}

	time_t now = time(NULL);
	char clock_text[6] = "--:--";
	wiilink_clock(clock_text, now);
	wiilink_state_t link = wiilink_state();
	bool online = link == WL_STATE_ONLINE, busy = link == WL_STATE_CONNECTING;
	int w_ink = online ? C_GREEN : busy ? C_GOLD : C_DIM;
	if (online || busy) {
		for (int i = 0; i < 3; ++i)
			fill(105 + i * 3, 24 - i * 3, 2, 3 + i * 3, w_ink);
		text(115, 19, online ? "ON" : "..", w_ink, -1);
	} else {
		text(106, 19, "OFF", w_ink, -1);
	}
	fill(133, 18, 1, 9, C_LINE);
	fill(136, 19, 8, 8, sd_ok ? C_TEXT : C_RED);
	fill(138, 17, 6, 2, sd_ok ? C_TEXT : C_RED);
	for (int i = 0; i < 3; ++i) fill(138 + i * 2, 18, 1, 3, C_BAND);
	text(146, 19, sd_space(now), C_TEXT, 4);
	fill(180, 18, 1, 9, C_LINE);
	text_right(TU1, 19, clock_text, C_GOLD);
	fill(TU0, 31, TU1 - TU0, 1, C_LINE);

	entry_t *item = NULL;
	if (tab == T_SYSTEM) {
		thumbs_update(-1, NULL, 0);
		draw_system_deck(true);
		goto draw_tate_footer;
	}

	list_t *l = &lists[tab];
	int rows = visible_rows();
	if (l->sel >= l->n) l->sel = l->n ? l->n - 1 : 0;
	item = l->n ? &l->e[l->sel] : NULL;
	bool panel = item && (item->action == A_GAME || item->action == A_WARE);
	thumbs_game(library, panel ? item->name : NULL, panel ? item->path : NULL,
	              held_prev & (K_UP | K_DOWN | K_LEFT | K_RIGHT));

	text(TU0, 35, "ARCADE / TATE", C_GOLD, -1);
	if (has_update_available()) {
		pill(125, 33, 22, C_GREEN);
		narrow_text(128, 35, "UPD", C_BG);
	}
	{
		char cnt[16];
		snprintf(cnt, sizeof(cnt), "%d GAMES", l->n);
		text_right(TU1, 35, cnt, C_DIM);
	}

	if (panel) {
		preview_tate(0, TU0 + 1, 56);
		preview_tate(1, TU1 - TATE_THUMB_W - 1, 56);
	}

	int list_y = 139;
	int list_r = TU1 - 7;
	if (l->sel < l->top) l->top = l->sel;
	if (l->sel >= l->top + rows) l->top = l->sel - rows + 1;
	if (l->n == 0) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		const char *nogames = pad_lay[4] ? "NO GAMES  A BACK" : "NO GAMES  B BACK";
#else
		const char *nogames = "NO GAMES  B BACK";
#endif
		text_center(list_y + 54, nogames, C_DIM);
	}
	for (int r = 0; r < rows && l->top + r < l->n; r++) {
		int i = l->top + r;
		entry_t *e = &l->e[i];
		int y = list_y + r * ROW_H;
		int sel = (i == l->sel);
		if (sel) fill(TU0, y - 1, list_r - TU0, ROW_H, C_SEL);
		int x = TU0 + 3;
		int namemax = (list_r - x) / 8;
		int extra = (int)strlen(e->name) - namemax;
		int pixels = 0;
		if (sel) {
			static int prev_index = -1, tick;
			if (prev_index != i) tick = 0;
			prev_index = i;
			if (extra > 0) {
				if (++tick > 120 + extra * 16) tick = 0;
				if (tick > 60) pixels = (tick - 60) / 2;
				if (pixels > extra * 8) pixels = extra * 8;
			}
		}
		int color = sel ? C_SELTXT : C_TEXT;
		if (!sel && extra > 0) {
			text(x, y, e->name, color, namemax - 1);
			for (int d = 0; d < 3; d++) fill(x + 8 * (namemax - 1) + 3 * d, y + 6, 2, 1, C_DIM);
		} else {
			clipped_text(x - pixels % 8, y, e->name + pixels / 8, color, namemax + 1, x, x + 8 * namemax);
		}
	}
	if (l->top > 0) scroll_arrow(list_r + 1, list_y + 4, -1);
	if (l->top + rows < l->n) scroll_arrow(list_r + 1, list_y + (rows - 1) * ROW_H + 2, 1);

	int dy = 273;
	fill(TU0, dy, TU1 - TU0, 1, C_LINE);
	if (item) {
		char cnt[24];
		snprintf(cnt, sizeof(cnt), "%d/%d", l->sel + 1, l->n);
		int width = TU1 - TU0 - 8 * (int)strlen(cnt) - 4;
		if ((int)strlen(item->name) * 8 <= width)
			text(TU0, dy + 4, item->name, C_DIM, -1);
		else
			compact_detail(dy + 4, item->name, width);
		text_right(TU1, dy + 4, cnt, C_DIM);
	}

	draw_tate_footer:;
	int fy = 294;
	fill(0, 290, TW, 16, C_BAND);
	const char *wl_ban = wiilink_banner();
	if (wl_ban[0]) {
		if ((int)strlen(wl_ban) * 8 > TU1 - TU0) narrow_center_in(TU0, TU1 - TU0, fy, wl_ban, C_GOLD);
		else text_center(fy, wl_ban, C_GOLD);
	} else if (message_timer > 0) {
		if ((int)strlen(message) * 8 > TU1 - TU0) narrow_center_in(TU0, TU1 - TU0, fy, message, C_GOLD);
		else text_center(fy, message, C_GOLD);
		message_timer--;
	} else if (update_toast_timer > 0 && has_update_available()) {
		draw_update_toast(fy, true);
		update_toast_timer--;
	} else if (prog_scan_warning) {
		text_center(fy, "480P SET: NO 240P VC", C_ORANGE);
	} else if (tab == T_SYSTEM) {
		tate_system_footer(fy);
	} else {
		const char rail[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
		int index = item ? rail_bucket(item->name[0]) : 0;
		int rx = TU0 + 1;
		for (int i = 0; i < 27; i++) {
			char chs[2] = { rail[i], 0 };
			int ax = rx + 6 * i;
			if (i == index) {
				fill(ax - 1, fy - 2, 7, 11, C_GOLD);
				narrow_text(ax, fy, chs, C_BG);
			} else {
				narrow_text(ax, fy, chs, C_DIM);
			}
		}
		narrow_key_hint(183, fy, "SEL", "SYS", has_update_available() ? C_GREEN : C_GOLD);
	}
	rot90 = false;
}

static void draw(void)
{
	static_frame++;
	if (tate_mode()) { draw_tate(); return; }
	fill(0, 0, W, H, C_BG);

	/* header band (16px CRT title-safe content inside y: 17..28) */
	fill(0, 15, W, 15, C_BAND);
	/* Rounded CRT bezel and swept raster lines on the 320x240 grid. */
	fill(X0 + 10, 17, 16, 12, C_TEXT);
	fill(X0 +  8, 18, 20, 10, C_TEXT);
	fill(X0 + 10, 19, 16,  8, C_BG);
	fill(X0,      19,  7,  2, C_GOLD);
	fill(X0 +  2, 22,  5,  2, C_ORANGE);
	fill(X0 +  4, 25,  3,  2, C_RED);
	fill(X0 + 12, 19, 12,  2, C_GOLD);
	fill(X0 + 11, 22, 14,  2, C_ORANGE);
	fill(X0 + 12, 25, 12,  2, C_RED);
	text(X0 + 36, 19, "SCANLINE", C_GOLD, -1);
	status_modules();
	fill(X0, 31, X1 - X0, 1, C_LINE);

	list_t *l = &lists[tab];
	int rows = visible_rows(), list_y = LIST_Y;
	if (l->sel >= l->n) l->sel = l->n ? l->n - 1 : 0;
	entry_t *item = l->n ? &l->e[l->sel] : NULL;
	if (tab == T_SYSTEM) {
		thumbs_update(-1, NULL, 0);
		draw_system_deck(false);
		goto draw_footer;
	}
	bool panel = tab == T_GAMES && library >= 0 && item &&
	             (item->action == A_GAME || item->action == A_WARE);
	thumbs_game(library, panel ? item->name : NULL, panel ? item->path : NULL,
	              held_prev & (K_UP | K_DOWN | K_LEFT | K_RIGHT));
	if (panel) {
		preview(0, 41);
		preview(1, 130);
	}
	int right = panel ? LIST_END : X1;
	if (tab == T_GAMES && library >= 0) {
		char heading[48];
		const char *sub = folder_name(library, active_folder);
		if (sub) snprintf(heading, sizeof(heading), "%s / %s",
		                  library == ARCADE ? "ARCADE" : systems[library].tag, sub);
		else {
			strcpy(heading, systems[library].name);
			if (!panel && library != ARCADE && library != PSX && library != SEGACD && library != WIIWARE) {
				int first = 0;
				while (first < l->n && l->e[first].action == A_FOLDER) ++first;
				char count[32];
				snprintf(count, sizeof(count), "%d GAMES", l->n-first);
				text_right(X1, list_y, count, C_DIM);
			}
		}
		text(X0, list_y, heading, C_GOLD, (right-X0)/8);
		list_y += ROW_H;
	}
	/* list */
	if (l->sel < l->top) l->top = l->sel;
	if (l->sel >= l->top + rows) l->top = l->sel - rows + 1;
	if (l->n == 0) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		const char *nogames = library == PCFPS ? "ADD DATA TO ROMS/PCFPS" : pad_lay[4] ? "NO GAMES FOUND  A BACK" : "NO GAMES FOUND  B BACK";
#else
		const char *nogames = "NO GAMES FOUND  B BACK";
#endif
		text_center(list_y + 60, tab == T_GAMES ? nogames : "NOTHING INSTALLED", C_DIM);
	}
	for (int r = 0; r < rows && l->top + r < l->n; r++) {
		int i = l->top + r;
		entry_t *e = &l->e[i];
		int y = list_y + r * ROW_H;
		int sel = (i == l->sel);
		if (sel) fill(X0, y-1, right-X0, ROW_H, C_SEL);
		const char *name = e->action == A_MUSIC ? (music ? "MENU MUSIC: ON" : "MENU MUSIC: OFF") :
		                   e->action == A_WIILINK ? wiilink_status_label() : e->name;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		if (e->action == A_TRIGGER)
			name = pad_lay[3] == 1 ? "MENU TRIGGER: MODE ONLY" : (pad_lay[3] == 2 ? "MENU TRIGGER: L3+R3 ONLY" : "MENU TRIGGER: BOTH");
		else if (e->action == A_MENUSWAP)
			name = pad_lay[4] ? "MENU A/B: B=OK A=BACK" : "MENU A/B: A=OK B=BACK";
#endif
		int x = X0 + 3;
		int namemax = panel ? (right-x)/8 : (X1-x-48)/8;
		int extra = (int)strlen(name) - namemax;
		int pixels = 0;
		if (sel) {
			static int prev_tab = -1, prev_index = -1, prev_lib = -2, prev_folder = -1, tick;
			if (prev_tab!=tab || prev_index!=i || prev_lib!=library || prev_folder!=active_folder) tick = 0;
			prev_tab=tab; prev_index=i; prev_lib=library; prev_folder=active_folder;
			if (extra > 0) {
				/* Pause at both ends, then move a single pixel every other field. */
				if (++tick > 120+extra*16) tick=0;
				if (tick>60) pixels = (tick-60)/2;
				if (pixels>extra*8) pixels=extra*8;
			}
		}
		int color = sel ? C_SELTXT : (e->action == A_FOLDER || (e->action == A_LIBRARY && library == ARCADE)) ? C_GOLD : C_TEXT;
		if (panel && !sel && extra > 0) {
			text(x, y, name, color, namemax-1);
			for (int d=0; d<3; d++) fill(x+8*(namemax-1)+3*d, y+6, 2, 1, C_DIM);
		} else {
			clipped_text(x-pixels%8, y, name+pixels/8, color, namemax+1, x, x+8*namemax);
		}
		if (!panel) {
			const char *tag = e->tag;
			int tcol = e->tag_color;
			if (e->action == A_WIILINK) {
				wiilink_state_t st = wiilink_state();
				tag = st == WL_STATE_ONLINE ? "ON" : st == WL_STATE_CONNECTING ? ".." : "OFF";
				tcol = st == WL_STATE_ONLINE ? C_GREEN : st == WL_STATE_CONNECTING ? C_GOLD : C_DIM;
			}
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
			else if (e->action == A_PADLAYOUT) {
				tag = "USB";
				tcol = C_GOLD;
			} else if (e->action == A_TRIGGER) {
				tag = "PAD";
				tcol = C_GOLD;
			} else if (e->action == A_MENUSWAP) {
				tag = "NAV";
				tcol = C_GOLD;
			}
#endif
			text_right(X1-7, y, tag, sel ? C_SELTXT : tcol);
		}
	}
	if (l->top > 0) scroll_arrow(panel ? right+1 : X1-6, list_y+5, -1);
	if (l->top + rows < l->n) scroll_arrow(panel ? right+1 : X1-6, list_y+(rows-1)*ROW_H+2, 1);

	int fy = LIST_Y + ROWS * ROW_H + 3;
	fill(X0, fy, right - X0, 1, C_LINE);
	if (item) {
		char cnt[24];
		snprintf(cnt, sizeof(cnt), "%d/%d", l->sel + 1, l->n);
		const char *detail = panel ? item->name : item->detail;
		if (item->action == A_WIILINK) detail = wiilink_status_detail();
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		static char lay_sum[36];
		if (item->action == A_PADLAYOUT) {
			snprintf(lay_sum, sizeof(lay_sum), "2B:%s GEN:%s 4B:%s",
			         pad_lay[0] ? "A/X" : "B/A",
			         pad_lay[1] ? "ABX" : "XAB",
			         pad_lay[2] ? "XBOX" : "PHYS");
			detail = lay_sum;
		} else if (item->action == A_TRIGGER) {
			detail = pad_lay[3] == 1 ? "ONLY MODE/GUIDE OPENS PAUSE"
			       : (pad_lay[3] == 2 ? "ONLY L3+R3 OPENS PAUSE" : "MODE OR L3+R3 OPENS PAUSE");
		} else if (item->action == A_MENUSWAP) {
			detail = pad_lay[4] ? "NINTENDO: B CONFIRM, A BACK" : "XBOX: A CONFIRM, B BACK";
		}
#endif
		int width = right-X0-8*(int)strlen(cnt)-4;
		if ((int)strlen(detail)*8 <= width)
			text(X0, fy+5, detail, C_DIM, -1);
		else
			compact_detail(fy+5, detail, width);
		text_right(right, fy+5, cnt, C_DIM);
	}
	draw_footer:;
	int bar_y = 214;
	fill(0, 210, W, 16, C_BAND);
	const char *wl_ban = wiilink_banner();
	if (wl_ban[0]) {
		if ((int)strlen(wl_ban) * 8 > X1 - X0) narrow_center_in(X0, X1 - X0, bar_y, wl_ban, C_GOLD);
		else text_center(bar_y, wl_ban, C_GOLD);
	} else if (message_timer > 0) {
		if ((int)strlen(message) * 8 > X1 - X0) narrow_center_in(X0, X1 - X0, bar_y, message, C_GOLD);
		else text_center(bar_y, message, C_GOLD);
		message_timer--;
	} else if (update_toast_timer > 0 && has_update_available()) {
		draw_update_toast(bar_y, false);
		update_toast_timer--;
	} else if (prog_scan_warning) {
		text_center(bar_y, "WII SET TO 480P: VC WILL NOT BE 240P", C_ORANGE);
	} else {
		action_bar(bar_y, item);
	}
}

static void splash(const char *line1, const char *line2)
{
	rot90 = tate_mode();
	int cw = rot90 ? TW : W, ch = rot90 ? TH : H;
	int inset = rot90 ? 16 : 40;
	int by = (ch - 48) / 2;
	fill(0, 0, cw, ch, C_BG);
	fill(inset, by, cw - inset * 2, 48, C_BAND);
	fill(inset, by, cw - inset * 2, 1, C_LINE);
	fill(inset, by + 47, cw - inset * 2, 1, C_LINE);
	text_center(by + 12, line1, C_GOLD);
	if (line2) {
		char shortline[30];
		int maxc = rot90 ? 24 : 29;
		snprintf(shortline, sizeof(shortline), "%.*s", maxc, line2);
		text_center(by + 28, shortline, C_DIM);
	}
	rot90 = false;
	flip();
}

/* ------------------------------------------------------------------ launching */

#define EXECUTE_ADDR ((u8 *)APP_BASE)
#define BOOTER_ADDR  ((u8 *)LOADER_BASE)
#define ARGS_ADDR    ((struct __argv *)COMMAND_BASE)

static bool wpad_up = false, isfs_up = false;

static void shutdown_io(void)
{
	bg_update_cancel();
	wiilink_shutdown();
	audio_shutdown();
	thumbs_close();
	usbpad_shutdown();
	if (wpad_up) { WPAD_Shutdown(); wpad_up = false; }
	if (isfs_up) { ISFS_Deinitialize(); isfs_up = false; }
	if (sd_ok) { fatUnmount("sd:"); sd_ok = false; }
}

/* Tear the system down, then (with nothing else running) drop the booter in and run it.
   The booter is copied last so no live allocation or stack can clobber it. */
static void jump_to_booter(void)
{
	SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
	IRQ_Disable();
	memcpy(BOOTER_ADDR, app_booter_bin, app_booter_bin_size);
	DCFlushRange(BOOTER_ADDR, app_booter_bin_size);
	ICInvalidateRange(BOOTER_ADDR, app_booter_bin_size);
	((void (*)(void))BOOTER_ADDR)();
}

/* Validate the return image while errors can still be displayed. */
static bool stage_menu(void)
{
	FILE *f = fopen("sd:/apps/" SELF_DIR "/boot.dol", "rb");
	if (!f) return false;
	crashlog_recovery(NULL,0,0);
	u8 *image = (u8 *)RETURN_BASE;
	size_t n = fread(image, 1, RETURN_LIMIT - RETURN_BASE, f);
	bool complete = feof(f) && !ferror(f);
	fclose(f);
	if (!complete || n < 256 || !memcmp(image, "\177ELF", 4) || executable_type(image, n) != 1)
		return false;
	DCFlushRange(image, n);
	crashlog_recovery(return_bin,return_bin_size,n);
	return true;
}

/* The libogc CRT copies commandLine and builds argv itself. */
static const char *launch_dol(const command_t *cmd, bool game)
{
	const char *path = cmd->bytes;
	FILE *f = fopen(path, "rb");
	if (!f) return !strcmp(path, GECKO_DOL) ? "MISSING GECKO-BOOT.DOL" : "MISSING DOL";
	long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
	if (size < 256 || size > LOADER_BASE-APP_BASE || fseek(f, 0, SEEK_SET)) {
		fclose(f); return "BAD EXECUTABLE SIZE";
	}
	size_t got = fread(EXECUTE_ADDR, 1, size, f);
	fclose(f);
	if (got != (size_t)size) return "SD READ FAILED";
	if (!strcmp(path, GECKO_DOL)) {
		/* Pin the clean-room GPLv2 helper with IOS251 enforcement and the pause/exit panel. */
		static const unsigned char expected[] = {0x53,0x8a,0x5b,0xb5,0xa0,0x9d,0x25,0x05,0x27,0xa1,0xcf,0xa0,0x32,0xc5,0x95,0x68,0xf6,0x55,0x84,0x48,0xe2,0xf5,0x23,0xd7,0x93,0xbe,0x53,0x50,0x4e,0x06,0x02,0x10};
		unsigned char hash[32];
		br_sha256_context ctx;
		br_sha256_init(&ctx);
		br_sha256_update(&ctx, EXECUTE_ADDR, size);
		br_sha256_out(&ctx, hash);
		if (memcmp(hash, expected, sizeof hash)) return "UNSUPPORTED GECKO HELPER";
	}
	int type = executable_type(EXECUTE_ADDR, size);
	if (type < 0) return "INVALID DOL OR ELF";
	if (!type && cmd->count > 1) return "APP CANNOT ACCEPT ARGUMENTS";
	u32 mode = game;
	if (game && strcmp(path, GECKO_DOL) && memcmp(EXECUTE_ADDR, "\177ELF", 4)
	    && prepare_reload(EXECUTE_ADDR, !strncmp(path, "sd:/apps/retroarch-", 19))) {
		if (!stage_menu()) return "CHECK MENU240 BOOT.DOL";
		mode = GAME_RELOAD;
	}
	DCFlushRange(EXECUTE_ADDR, size);
	struct __argv *a = ARGS_ADDR;
	memset(a, 0, sizeof(*a));
	if (type) {
		a->argvMagic = ARGV_MAGIC;
		a->commandLine = (char *)(a + 1);
		a->length = cmd->length + 1;
		a->argc = cmd->count;
		memcpy(a->commandLine, cmd->bytes, a->length);
	}
	DCFlushRange(a, sizeof(*a) + a->length);
	*(vu32 *)GAME_FLAG = mode;
	DCFlushRange((void *)GAME_FLAG, 32);
	if (game && !save_state(true)) return "CANNOT SAVE RETURN POSITION";
	shutdown_io();
	jump_to_booter();
	return "BOOTER RETURNED";
}

static const char *launch_entry(entry_t *e)
{
	command_t cmd = {0};
	if (e->action == A_WARE) {
		const char *error = video_code(e->tid);
		if (error) return error;
		if (!wiiware_command(&cmd, e->tid))
			return "INVALID WIIWARE ID";
	} else if (e->action == A_GAME) {
		if (library != HOMEBREW) {
			FILE *rom = fopen(e->path, "rb");
			if (!rom) return "GAME MISSING - RESCAN WITH B";
			fclose(rom);
		}
		if (library == PCFPS) {
			const char *missing = fps_missing(e->path);
			if (missing) return missing;
		}
		if (!game_command(&cmd, library, e->path)) return "INVALID GAME PATH";
	} else return "INVALID ENTRY";
	return launch_dol(&cmd, true);
}

/* Real Wii Menu. If Priiloader autoboots us, a plain return-to-menu would land right
   back here, so leave Priiloader's "Pune" magic word (= boot the System Menu, skip
   autoboot). Without Priiloader the word is just ignored. */
static void go_wii_menu(void)
{
	shutdown_io();
	vu8 *m = (vu8 *)0x8132FFFB;
	m[0] = 'P'; m[1] = 'u'; m[2] = 'n'; m[3] = 'e';
	DCFlushRange((void *)0x8132FFE0, 0x40);
	SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

/* Homebrew Channel: launch whichever HBC title is installed (newest first), so this
   works even when Priiloader started us and there is no HBC return stub. */
static void go_hbc(void)
{
	static const u64 ids[] = { 0x000100014F484243ULL /* OHBC */, 0x000100014C554C5AULL /* LULZ */,
	                           0x00010001AF1BF516ULL, 0x000100014A4F4449ULL /* JODI */, 0x0001000148415858ULL /* HAXX */ };
	save_state(false);
	for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		u32 sz;
		if (ES_GetStoredTMDSize(ids[i], &sz) < 0) continue;
		splash("HOMEBREW CHANNEL", NULL);
		shutdown_io();
		WII_LaunchTitle(ids[i]);
		exit(0); /* only returns on failure */
	}
	shutdown_io();
	exit(0);
}

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static int bg_upd_poll_stop(unsigned bytes)
{
	(void)bytes;
	return __atomic_load_n(&bg_upd_stop, __ATOMIC_ACQUIRE);
}

static int bg_upd_fetch(const char *asset, void *data, size_t len)
{
	return github_fetch_bg(asset, data, len, bg_upd_own_net, bg_upd_poll_stop);
}

static void *bg_upd_worker(void *arg)
{
	(void)arg;
	UpdateNotify tmp;
	update_notify_reset(&tmp);
	if (!__atomic_load_n(&bg_upd_stop, __ATOMIC_ACQUIRE))
		(void)update_notify_check(&tmp, bg_upd_fetch);
	bg_upd_result = tmp;
	__atomic_store_n(&bg_upd_done, 1, __ATOMIC_RELEASE);
	return NULL;
}

static void bg_update_finish(void)
{
	if (!bg_upd_running) return;
	LWP_JoinThread(bg_upd_thread, NULL);
	bg_upd_running = false;
	if (!__atomic_load_n(&bg_upd_stop, __ATOMIC_ACQUIRE) &&
	    update_notify_available(&bg_upd_result)) {
		char toast[48];
		bg_upd_notify = bg_upd_result;
		if (update_notify_take_toast(&bg_upd_notify, tate_mode(), toast, sizeof toast))
			update_toast_timer = 360;
	}
}

static void bg_update_cancel(void)
{
	if (!bg_upd_running) return;
	__atomic_store_n(&bg_upd_stop, 1, __ATOMIC_RELEASE);
	LWP_JoinThread(bg_upd_thread, NULL);
	bg_upd_running = false;
}

static void bg_update_poll(void)
{
	if (bg_upd_running) {
		if (__atomic_load_n(&bg_upd_done, __ATOMIC_ACQUIRE))
			bg_update_finish();
		return;
	}
	if (bg_upd_started_once || bg_upd_showcase_active || !sd_ok || power_req || reset_req)
		return;
	if (bg_upd_delay_frames > 0) {
		bg_upd_delay_frames--;
		return;
	}
	wiilink_state_t ws = wiilink_state();
	if (ws == WL_STATE_CONNECTING || ws == WL_STATE_OFFLINE)
		return;
	if (ws == WL_STATE_ONLINE) {
		if (wiilink_busy() || wiilink_client_active())
			return;
		bg_upd_own_net = 0;
	} else {
		bg_upd_own_net = 1;
	}
	/* Read github.txt on main thread so the worker never touches SD/FAT. */
	if (!github_config()) {
		bg_upd_started_once = true;
		return;
	}
	bg_upd_started_once = true;
	__atomic_store_n(&bg_upd_stop, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&bg_upd_done, 0, __ATOMIC_RELEASE);
	if (LWP_CreateThread(&bg_upd_thread, bg_upd_worker, NULL,
	                     net_worker_stack, sizeof net_worker_stack, 40) >= 0) {
		bg_upd_running = true;
	}
}

static void wiilink_before_sd_io(void)
{
	thumbs_close();
	bgm_stop();
}

static void wiilink_after_sd_io(void)
{
	if (menu_bgm_should_play(0, bgm_allowed, sd_ok, music)) bgm_start();
}
#endif

static void wiilink_service(void)
{
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	if (bg_upd_running) {
		if (__atomic_load_n(&bg_upd_done, __ATOMIC_ACQUIRE))
			bg_update_finish();
		else
			return;
	}
	list_t *l = &lists[tab];
	static const char *tab_names[T_COUNT] = { "GAMES", "SYSTEM" };
	wiilink_env_t env = {
		.version = VERSION,
		.mode_name = mode_name,
		.tab_name = tab_names[tab],
		.library_name = (tab == T_GAMES && library >= 0) ? systems[library].name : "",
		.selection_name = (l->n && l->sel < l->n) ? l->e[l->sel].name : "",
		.sd_ok = sd_ok != 0,
		.front_fb = xfb[cur_xfb ^ 1] + y_off * (rmode->fbWidth / 2),
		.before_sd_io = wiilink_before_sd_io,
		.after_sd_io = wiilink_after_sd_io,
	};
	wiilink_poll(&env);
	char act_path[WIILINK_MAX_PATH];
	wiilink_action_t act = wiilink_take_action(act_path, sizeof(act_path));
	if (act == WL_ACT_NONE) return;
	if (act == WL_ACT_RELOAD) {
		save_state(false);
		command_t cmd = {0};
		if (sd_ok && command_add(&cmd, "sd:/apps/" SELF_DIR "/boot.dol")) {
			splash("WIILINK RELOAD", NULL);
			launch_dol(&cmd, false);
		}
		snprintf(message, sizeof(message), "WIILINK RELOAD FAILED");
		message_timer = 240;
	} else if (act == WL_ACT_REBOOT) {
		bool to_menu = !strcasecmp(act_path, "menu");
		save_state(false);
		splash(to_menu ? "WII MENU" : "WIILINK REBOOT", NULL);
		shutdown_io();
		SYS_ResetSystem(to_menu ? SYS_RETURNTOMENU : SYS_RESTART, 0, 0);
	} else if (act == WL_ACT_LAUNCH) {
		command_t cmd = {0};
		size_t plen = strlen(act_path);
		bool is_exec = plen >= 4 && (!strcasecmp(act_path + plen - 4, ".dol") ||
		                             !strcasecmp(act_path + plen - 4, ".elf"));
		const char *err = NULL;
		if (is_exec) {
			if (command_add(&cmd, act_path)) {
				splash("WIILINK LAUNCH", act_path + 4);
				err = launch_dol(&cmd, false);
			} else err = "INVALID LAUNCH PATH";
		} else {
			int best = -1;
			size_t best_len = 0;
			for (int c = 0; c < CORES; c++) {
				if (c == WIIWARE || c == HOMEBREW || !systems[c].root) continue;
				size_t rlen = strlen(systems[c].root);
				if (rlen > best_len && !strncmp(act_path, systems[c].root, rlen) &&
				    act_path[rlen] == '/') {
					best = c;
					best_len = rlen;
				}
			}
			if (best >= 0 && game_command(&cmd, (enum core)best, act_path)) {
				splash("WIILINK LAUNCH", act_path + 4);
				err = launch_dol(&cmd, true);
			} else err = "UNSUPPORTED LAUNCH PATH";
		}
		if (err) {
			snprintf(message, sizeof(message), "WIILINK: %.28s", err);
			message_timer = 240;
		}
	}
#endif
}

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static void run_padlayout_menu(void)
{
	static const char *const rows[3] = { "2-BTN (NES/GB/PCE)", "GENESIS / SEGA CD", "4-BTN (SNES/PS1)" };
	static const char *const tate_rows[3] = { "2-BTN", "GENESIS", "4-BTN" };
	static const char *const vals[3][2] = {
		{ "B=A A=B", "A=A X=B" }, { "X-A-B ROW", "A-B-X" }, { "PHYSICAL", "XBOX LABELS" }
	};
	static const char *const desc[3][2] = {
		{ "NINTENDO: RIGHT B=A, BOTTOM A=B", "THUMB ROLL: BOTTOM A=A, LEFT X=B" },
		{ "PHYSICAL ROW: X=A  A=B  B=C",     "ALT LAYOUT: A=A  B=B  X=C"        },
		{ "PHYSICAL DIAMOND (SNES / PS1)",   "SWAPPED AB/XY (XBOX LABELS)"      }
	};
	load_padlayout();
	int sel = 0, rel = 0;
	for (;;) {
		if (power_req || reset_req) return;
		wiilink_service();
		draw();
		bool tate = tate_mode();
		rot90 = tate;
		int bx = 16, by = tate ? 74 : 44, bw = tate ? 208 : 288, bh = tate ? 172 : 152;
		fill(bx, by, bw, bh, C_LINE);
		fill(bx + 2, by + 2, bw - 4, bh - 4, C_BG);
		fill(bx + 2, by + 2, bw - 4, 20, C_BAND);
		text_center(by + 8, "USB BUTTON LAYOUT", C_GOLD);
		fill(bx + 2, by + 22, bw - 4, 1, C_LINE);
		for (int i = 0; i < 3; i++) {
			int ry = by + (tate ? 34 : 32) + i * (tate ? 28 : 24), s = (i == sel);
			if (s) fill(bx + (tate ? 5 : 6), ry - 4, bw - (tate ? 10 : 12), tate ? 20 : 18, C_SEL);
			text(bx + (tate ? 8 : 10), ry + (tate ? 2 : 1), tate ? tate_rows[i] : rows[i], s ? C_SELTXT : C_TEXT, 18);
			char vbuf[20];
			snprintf(vbuf, sizeof(vbuf), s ? "< %s >" : "%s", vals[i][pad_lay[i]]);
			text_right(bx + bw - (tate ? 8 : 10), ry + (tate ? 2 : 1), vbuf, s ? C_SELTXT : C_GOLD);
		}
		fill(bx + (tate ? 8 : 10), by + (tate ? 120 : 108), bw - (tate ? 16 : 20), 1, C_LINE);
		if (tate) {
			narrow_center_in(bx + 2, bw - 4, by + 129, desc[sel][pad_lay[sel]], C_DIM);
			narrow_center_in(bx + 2, bw - 4, by + 149,
			                 pad_lay[4] ? "B / L / R TOGGLE    A BACK" : "A / L / R TOGGLE    B BACK", C_GOLD);
		} else {
			text_center(by + 116, desc[sel][pad_lay[sel]], C_DIM);
			text_center(by + 134, pad_lay[4] ? "B / L / R TOGGLE    A BACK" : "A / L / R TOGGLE    B BACK", C_GOLD);
		}
		rot90 = false;
		flip();
		int held = read_held();
		int k = read_keys(held);
		if (rel < 3) { if (held & K_A) rel = 0; else rel++; k &= ~K_A; }
		audio_play_sfx(sfx_overlay_sound(k));
		if (k & K_B) return;
		if (k & K_UP) sel = (sel + 2) % 3;
		else if (k & K_DOWN) sel = (sel + 1) % 3;
		else if (k & (K_A | K_LEFT | K_RIGHT)) {
			pad_lay[sel] ^= 1;
			if (!save_padlayout()) { strcpy(message, "SAVE FAILED"); message_timer = 150; }
		}
	}
}
#endif

static void dim_backdrop(void)
{
	for (int i = 0; i < W * H; i++) {
		u32 p = fb[i];
		int y0 = (int)((p >> 24) & 0xffu);
		int cb = (int)((p >> 16) & 0xffu);
		int y1 = (int)((p >> 8) & 0xffu);
		int cr = (int)(p & 0xffu);
		y0 = y0 > 16 ? 16 + ((y0 - 16) * 5) / 16 : 16;
		y1 = y1 > 16 ? 16 + ((y1 - 16) * 5) / 16 : 16;
		cb = 128 + ((cb - 128) >> 1);
		cr = 128 + ((cr - 128) >> 1);
		fb[i] = ((u32)y0 << 24) | ((u32)cb << 16) | ((u32)y1 << 8) | (u32)cr;
	}
}

static void draw_pin_modal(const pin_modal_t *m)
{
	bool tate = tate_mode();
	rot90 = tate;
	const int cw = tate ? TW : W;
	const int mw = tate ? 190 : 184;
	const int mh = tate ? 220 : 196;
	int mx = (cw - mw) / 2 + pin_modal_shake_dx(m);
	int my = tate ? 50 : 22;
	int lsecs = pin_guard_lockout_secs(&pin_guard);
	bool locked = (lsecs > 0);
	bool is_ok = (m->flash_kind == PIN_FLASH_OK);
	bool is_err = (m->flash_kind == PIN_FLASH_ERR) || locked;
	int border_c = is_ok ? C_GREEN : is_err ? C_RED : C_LINE;

	/* Drop shadow & 2px integer-aligned outer frame (zero 1px CRT shimmer) */
	fill(mx + 3, my + 3, mw, mh, C_SHADOW);
	fill(mx, my, mw, mh, border_c);
	fill(mx + 2, my + 2, mw - 4, mh - 4, C_CARD);

	/* Header band */
	const int hdr_h = tate ? 22 : 20;
	const int hdr_ty = my + (tate ? 9 : 8);
	fill(mx + 2, my + 2, mw - 4, hdr_h, C_BAND);
	fill(mx + 2, my + 2 + hdr_h, mw - 4, 2, C_SUBLINE);
	const char *title = pin_modal_title(m);
	int title_c = is_ok ? C_GREEN : is_err ? C_RED : C_GOLD;
	int lock_c = is_ok ? C_GREEN : is_err ? C_RED : C_GOLD;
	draw_lock_icon(mx + 10, hdr_ty, lock_c, C_BAND, is_ok);
	text(mx + 22, hdr_ty, title, title_c, 16);
	if (m->mode == PIN_MODE_CHANGE) {
		const char *step_s = m->step == PIN_STEP_CURRENT ? "1/3" :
		                     m->step == PIN_STEP_NEW ? "2/3" : "3/3";
		narrow_right(mx + mw - 8, hdr_ty + 1, step_s, C_GOLD);
	}

	/* Status / subtitle banner */
	const int ban_y = my + (tate ? 30 : 27);
	const int ban_h = tate ? 13 : 11;
	const int ban_ty = ban_y + (tate ? 3 : 2);
	if (locked) {
		char lmsg[28];
		snprintf(lmsg, sizeof(lmsg), "LOCKED  WAIT %dS", lsecs);
		fill(mx + 10, ban_y, mw - 20, ban_h, C_SELRED);
		narrow_center_in(mx + 10, mw - 20, ban_ty, lmsg, C_SELTXT);
	} else if (m->flash_kind == PIN_FLASH_ERR && m->flash_timer > 0) {
		fill(mx + 10, ban_y, mw - 20, ban_h, C_SELRED);
		narrow_center_in(mx + 10, mw - 20, ban_ty, m->status_msg, C_SELTXT);
	} else if (is_ok) {
		fill(mx + 10, ban_y, mw - 20, ban_h, C_GREEN_BG);
		narrow_center_in(mx + 10, mw - 20, ban_ty, m->status_msg, C_GREEN);
	} else {
		narrow_center_in(mx, mw, ban_ty, pin_modal_subtitle(m), C_DIM);
	}

	/* Four bold LED-framed digit slots */
	const int sw = tate ? 34 : 30;
	const int sh = tate ? 28 : 24;
	const int sstep = tate ? 42 : 38;
	int sx0 = mx + (tate ? 15 : 20), sy = my + (tate ? 49 : 42);
	for (int i = 0; i < PIN_LEN; i++) {
		int sx = sx0 + i * sstep;
		bool filled = (i < m->len) || is_ok;
		bool active = (!locked && m->done_timer == 0 && i == m->len);
		int sc = is_ok ? C_GREEN : is_err ? C_RED : active ? C_GOLD : filled ? C_LINE : C_SUBLINE;
		int led_c = is_ok ? C_GREEN : is_err ? C_RED : active ? C_GOLD : filled ? C_GREEN : C_BAND;
		fill(sx, sy, sw, sh, sc);
		fill(sx + 2, sy + 2, sw - 4, sh - 4, C_MODAL);
		fill(sx + (tate ? 6 : 5), sy + (tate ? 5 : 4), sw - (tate ? 12 : 10), 2, led_c);
		if (filled) {
			if (!is_ok && i == m->len - 1 && m->reveal_timer > 0 && m->flash_kind == PIN_FLASH_NONE) {
				char db[2] = { m->digits[i], 0 };
				text(sx + (sw - 8) / 2, sy + (tate ? 12 : 10), db, C_SELTXT, 1);
			} else {
				int dc = is_ok ? C_GREEN : is_err ? C_RED : C_GOLD;
				int dx = sx + (sw - 6) / 2;
				int dy = sy + (tate ? 12 : 10);
				fill(dx + 1, dy, 4, 6, dc);
				fill(dx, dy + 1, 6, 4, dc);
			}
		} else if (active && ((static_frame / 20u) & 1u) == 0u) {
			int curw = tate ? 14 : 12;
			fill(sx + (sw - curw) / 2, sy + (tate ? 20 : 17), curw, 2, C_GOLD);
		}
	}

	/* Interactive 3x4 tactile keypad */
	static const char *const klabels[4][3] = {
		{ "1", "2", "3" },
		{ "4", "5", "6" },
		{ "7", "8", "9" },
		{ "CLR", "0", "DEL" }
	};
	const int bw = tate ? 52 : 48;
	const int bh = tate ? 24 : 22;
	const int kdx = tate ? 58 : 54;
	const int kdy = tate ? 28 : 25;
	int kx0 = mx + (tate ? 11 : 14), ky0 = my + (tate ? 84 : 72);
	for (int r = 0; r < 4; r++) {
		for (int c = 0; c < 3; c++) {
			int bx = kx0 + c * kdx;
			int by = ky0 + r * kdy;
			bool sel = (r == m->cur_row && c == m->cur_col);
			bool tap = sel && (m->tap_timer > 0);
			bool special = (r == 3 && (c == 0 || c == 2));
			if (sel && !locked && m->done_timer == 0) {
				fill(bx, by, bw, bh, C_GOLD);
				fill(bx + 2, by + 2, bw - 4, bh - 4, tap ? C_GOLD : C_SEL);
				if (special)
					narrow_center_in(bx, bw, by + (bh - 7) / 2 + 1, klabels[r][c], tap ? C_BG : C_SELTXT);
				else
					text(bx + (bw - 8) / 2, by + (bh - 8) / 2, klabels[r][c], tap ? C_BG : C_SELTXT, 1);
			} else {
				fill(bx, by, bw, bh, C_SHADOW);
				fill(bx, by, bw, bh - 2, locked ? C_MODAL : C_BAND);
				fill(bx, by, bw, 1, locked ? C_CARD : C_SUBLINE);
				int lc = locked ? C_SUBLINE : special ? C_DIM : C_TEXT;
				if (special)
					narrow_center_in(bx, bw, by + (bh - 9) / 2 + 1, klabels[r][c], lc);
				else
					text(bx + (bw - 8) / 2, by + (bh - 10) / 2, klabels[r][c], lc, 1);
			}
		}
	}

	/* Modal footer hints */
	fill(mx + 10, my + (tate ? 198 : 175), mw - 20, 2, C_SUBLINE);
	bool ab_swap = false;
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	ab_swap = pad_lay[4] != 0;
#endif
	const char *fhint = locked
		? (ab_swap ? "A: CANCEL" : "B: CANCEL")
		: (ab_swap ? "B: ENTER  A: BACK/CANCEL" : "A: ENTER  B: BACK/CANCEL");
	narrow_center_in(mx, mw, my + (tate ? 205 : 182), fhint, C_GOLD);
	rot90 = false;
}

static pin_res_t run_pin_modal(pin_mode_t mode)
{
	pin_modal_t m;
	pin_modal_open(&m, mode);
	int rel = 0;
	for (;;) {
		if (power_req || reset_req) return PIN_RES_CANCELLED;
		wiilink_service();
		draw();
		dim_backdrop();
		draw_pin_modal(&m);
		flip();

		int held = read_held();
		int k = read_keys(held);
		if (rel < 2) {
			if (held & K_A) rel = 0;
			else rel++;
			k &= ~K_A;
		}
		if (k & (K_A | K_B)) k &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT);
		if (k & (K_UP | K_DOWN)) k &= ~(K_LEFT | K_RIGHT);

		sfx_id_t sfx = pin_modal_update(&m, &pin_store, &pin_guard, k,
		                                sd_ok ? PIN_FILE : NULL, static_frame);
		if (sfx != SFX_NONE) audio_play_sfx(sfx);
		if (m.res != PIN_RES_OPEN) return m.res;
	}
}

static bool cycle_system_item(entry_t *e, int dir)
{
	if (!e) return false;
	if (e->action == A_MUSIC) {
		music = !music;
		if (music) {
			if (sd_ok) {
				remove(MUTE_FILE);
				if (menu_bgm_should_play(0, bgm_allowed, sd_ok, music)) bgm_start();
			}
		} else {
			bgm_stop();
			FILE *f = sd_ok ? fopen(MUTE_FILE, "wb") : NULL;
			if (f) fclose(f);
		}
		return true;
	}
	if (e->action == A_WIILINK) {
		bg_update_cancel();
		wiilink_toggle_or_retry();
		return true;
	}
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	if (e->action == A_TRIGGER) {
		pad_lay[3] = (unsigned char)((pad_lay[3] + (dir < 0 ? 2 : 1)) % 3);
		if (!save_padlayout()) { strcpy(message, "SAVE FAILED"); message_timer = 150; }
		return true;
	}
	if (e->action == A_MENUSWAP) {
		pad_lay[4] ^= 1;
		ab_swap_guard = true;
		{
			int ab = held_prev & (K_A | K_B);
			held_prev &= ~(K_A | K_B);
			if (ab & K_A) held_prev |= K_B;
			if (ab & K_B) held_prev |= K_A;
		}
		if (!save_padlayout()) { strcpy(message, "SAVE FAILED"); message_timer = 150; }
		return true;
	}
#else
	(void)dir;
#endif
	return false;
}

static void update_card(const char *status, const Release *r, const char *hint)
{
	draw();
	dim_backdrop();
	rot90 = tate_mode();
	int x = rot90 ? 20 : 60, y = rot90 ? 102 : 62;
	draw_card_frame(x, y, 200, 116, "SCANLINE UPDATE", C_LINE, C_GOLD);
	narrow_center_in(x, 200, y+15, "INSTALLED  V" VERSION, C_DIM);
	narrow_center_in(x, 200, y+32, status, C_TEXT);
	fill(x+12, y+46, 176, 1, C_SUBLINE);
	if (r) {
		char first[25] = {0};
		memcpy(first, r->note, 24);
		narrow_center_in(x, 200, y+56, first, C_TEXT);
		narrow_center_in(x, 200, y+68, r->note+24, C_TEXT);
	}
	narrow_center_in(x, 200, y+94, hint, C_GOLD);
	rot90 = false;
	flip();
}

static void check_updates(void)
{
	bg_update_cancel();
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	bg_upd_started_once = true;
#endif
	update_toast_timer = 0;
	const char *result = "SET GITHUB.TXT ON SD";
	Release r;
	if (!sd_ok) result = "NO SD CARD";
	else if (wiilink_busy()) result = "WIILINK BUSY";
	else if (github_config()) {
		wiilink_before_sd_io();
		wiilink_shutdown();
		update_card("CHECKING GITHUB", NULL, "PLEASE WAIT");
		int state = check_release(&r, github_fetch);
		result = state == -2 ? "CHECK NETWORK AND CLOCK" :
		         state == -1 ? "UNTRUSTED RELEASE" : "ALREADY UP TO DATE";
		if (state == 0) {
			update_notify_reset(&bg_upd_notify);
		}
		if (state > 0) {
			unsigned v = number(r.version);
			update_notify_set_available(&bg_upd_notify, v, &r);
			bg_upd_notify.toast_pending = 0;
			char label[32];
			snprintf(label, sizeof label, "VERIFIED  V%u.%u.%u", v/10000, v/100%100, v%100);
			int released = 0;
			result = "UPDATE CANCELLED";
			while (!power_req && !reset_req) {
				update_card(label, &r, pad_lay[4] ? "B INSTALL     A CANCEL" : "A INSTALL     B CANCEL");
				int keys = read_held() & (K_A|K_B);
				if (!keys) { if (released < 3) released++; continue; }
				if (released < 3) { released = 0; continue; }
				if (keys == K_A && !power_req && !reset_req) {
					struct statvfs st;
					update_card("INSTALLING", NULL, "KEEP POWER ON");
					result = "SD SPACE UNKNOWN";
					if (!statvfs("sd:/", &st)) {
						u64 free_bytes = (u64)st.f_bavail * (st.f_frsize ? st.f_frsize : st.f_bsize);
						result = install_release(&r, github_fetch, (void*)APP_BASE, free_bytes);
						if (!result) {
							/* Drop cached FAT sectors before reporting success. */
							fatUnmount("sd:");
							sd_ok = fatMountSimple("sd", &__io_wiisd);
							bool staged = sd_ok && staged_image(&r, (void*)APP_BASE);
							if (staged) update_notify_reset(&bg_upd_notify);
							result = staged ?
							         "READY - RESTART TO TRY" : "CHECK SD BEFORE RESTART";
						}
					}
				}
				break;
			}
		}
		wiilink_init();
		wiilink_after_sd_io();
		ab_swap_guard = true;
	}
	snprintf(message, sizeof message, "%s", result);
	message_timer = 300;
}

#include "art_ui.h"
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static int engine_ensure_support(void)
{
	int ok = setup_defaults();
	for (unsigned i = 0; i < WARE_COUNT; ++i)
		if (video_code(wiiware[i].tid)) ok = 0;
	return ok;
}
#include "engine_ui.h"
#endif
#include "online_wii.h"
static void do_action(entry_t *e)
{
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
    if (e->action == A_ENGINES) { engine_dialog(); return; }
    if (e->action == A_ART) { art_dialog(); return; }
    if (e->action == A_ONLINE) { run_online_menu(NULL, false, NULL); return; }
#endif
	if (e->action == A_UPDATE) { check_updates(); return; }
	if (e->action == A_LIBRARY) { games(e->tid, 0, false); return; }
	if (e->action == A_FOLDER) { games(library, e->tid, false); return; }
	if (e->action == A_MUSIC || e->action == A_TRIGGER ||
	    e->action == A_MENUSWAP || e->action == A_WIILINK) {
		cycle_system_item(e, 1);
		return;
	}
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	if (e->action == A_PADLAYOUT) { run_padlayout_menu(); return; }
#endif
	if (e->action == A_CHANGEPIN) {
		if (run_pin_modal(PIN_MODE_CHANGE) == PIN_RES_CHANGED) {
			strcpy(message, "PIN UPDATED");
			message_timer = 150;
		}
		return;
	}
	switch (e->action) {
	case A_GAME:
	case A_WARE: {
		splash("LOADING", e->name);
		const char *error = launch_entry(e);
		audio_play_sfx(SFX_CANCEL);
		if (!strcmp(error, "MISSING DOL")) {
			const char *path = e->action == A_WARE ? GECKO_DOL :
			                   library == HOMEBREW ? e->path :
			                   systems[library].dol;
			snprintf(message, sizeof(message), "MISSING %.28s", path ? path+9 : library == PCFPS ? "PC FPS CORE" : "ARCADE CORE");
		}
		else snprintf(message, sizeof(message), "%.36s", error);
		message_timer = 300;
		break;
	}
	case A_WIIMENU:
		if (run_pin_modal(PIN_MODE_WIIMENU) == PIN_RES_GRANTED) {
			save_state(false);
			splash("WII MENU", NULL);
			go_wii_menu();
		}
		break;
	case A_HBC:
		if (run_pin_modal(PIN_MODE_HBC) == PIN_RES_GRANTED)
			go_hbc();
		break;
	case A_REBOOT:
		if (power_arm_action != A_REBOOT || power_arm_timer <= 0) {
			power_arm_action = A_REBOOT;
			power_arm_timer = 180;
			return;
		}
		power_arm_action = 0;
		power_arm_timer = 0;
		save_state(false);
		shutdown_io();
		SYS_ResetSystem(SYS_HOTRESET, 0, 0);
		break;
	case A_POWEROFF:
		if (power_arm_action != A_POWEROFF || power_arm_timer <= 0) {
			power_arm_action = A_POWEROFF;
			power_arm_timer = 180;
			return;
		}
		power_arm_action = 0;
		power_arm_timer = 0;
		save_state(false);
		shutdown_io();
		SYS_ResetSystem(SYS_POWEROFF, 0, 0);
		break;
	}
}

#ifdef GECKO_BOOT
#include "../gecko/channel.h"
#endif

/* ------------------------------------------------------------------ main */

#ifdef WCL_TEST_DSI
__attribute__((noinline,noclone)) static void crash_test_fault(void)
{
    *(volatile u32 *)0x60000000 = 123;
}
__attribute__((noinline,noclone)) static void crash_test_entry(void)
{
    IRQ_Disable();
    crash_test_fault();
    asm volatile("nop");
}
#endif

int main(int argc, char **argv)
{
	/* The reload image is single-use. Never pass it to Homebrew. */
	if (!memcmp((void *)0x80001804, "STUBHAXXM240", 12)) {
		memset((void *)0x80001800, 0, 32);
		DCFlushRange((void *)0x80001800, 32);
		ICInvalidateRange((void *)0x80001800, 32);
	}
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
	/* USB 2.0 (/dev/usb/ven) and HIDv5 (/dev/usb/hid) require IOS58.
	 * Reload IOS58 unconditionally when installed (even if already on IOS58)
	 * so Priiloader autoboot (IOS80), hot-reloads, and return-from-emulator
	 * all start with fresh /dev/usb/ven and /dev/usb/hid sessions.
	 * Do not pre-open/close /dev/usb/ven or /dev/usb/hid mode 0 here
	 * before libogc USB_Initialize() runs. */
	{
		int b_ios = IOS_GetVersion();
		int reloaded = 0;
		u32 ios58_tmd = 0;
		if (ES_GetStoredTMDSize(0x000000010000003AULL, &ios58_tmd) >= 0) {
			if (IOS_ReloadIOS(58) >= 0)
				reloaded = 1;
		}
		usbpad_record_boot(b_ios, -998, -998, reloaded);
	}
#endif
	/* keep MEM2 >= APP_BASE free for the program we launch */
	if ((u32)SYS_GetArena2Hi() > APP_BASE) SYS_SetArena2Hi((void *)APP_BASE);

	SYS_Report("menu240: start ios=%d\n", IOS_GetVersion());
	video_init();
	SYS_Report("menu240: video ok\n");

#ifdef GECKO_BOOT
	/* Skip WPAD/USB/WiiLink init before boot_channel() so no /dev/usb/oh1,
	   /dev/usb/ven, /dev/usb/hid, or Wi-Fi handles stay open across IOS reload. */
	PAD_Init();
	SYS_SetPowerCallback(cb_power);
	SYS_SetResetCallback(cb_reset);
	ISFS_Initialize(); isfs_up = true;
	sd_ok = fatMountSimple("sd", &__io_wiisd);
	SYS_Report("menu240: gecko sd %d\n", sd_ok);
	/* On an error the same menu restores and consumes the pending state. */
	boot_channel(argc == 2 ? argv[1] : "");
	if (!wpad_up) {
		WPAD_Init(); wpad_up = true;
		WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS);
		WPAD_SetPowerButtonCallback(cb_wpad_power);
	}
	if (!isfs_up) { ISFS_Initialize(); isfs_up = true; }
	if (!sd_ok) sd_ok = fatMountSimple("sd", &__io_wiisd);
	usbpad_init();
	if (sd_ok) {
		crashlog_mounted();
		wiilink_init();
	}
#else
	WPAD_Init(); wpad_up = true;
	WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS);
	PAD_Init();
	SYS_SetPowerCallback(cb_power);
	WPAD_SetPowerButtonCallback(cb_wpad_power);
	SYS_SetResetCallback(cb_reset);

	SYS_Report("menu240: input ok\n");
	ISFS_Initialize(); isfs_up = true;
	usbpad_init();
	sd_ok = fatMountSimple("sd", &__io_wiisd);
	SYS_Report("menu240: sd %d\n", sd_ok);
	if (sd_ok) {
		crashlog_mounted();
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		stage_menu();
		for (unsigned i = 0; i < WARE_COUNT; ++i) {
			const char *error = video_code(wiiware[i].tid);
			if (error) SYS_Report("Scanline: %s %s\n", wiiware[i].id, error);
		}
#ifdef WCL_TEST_DSI
		crash_test_entry();
#endif
#endif
		wiilink_init();
	}
#endif

#ifdef FORWARDER
	/* Only the root DOL forwards. A missing argv can never cause a boot loop. */
	if (sd_ok) {
		command_t cmd = {0};
		command_add(&cmd, "sd:/apps/" SELF_DIR "/boot.dol");
		launch_dol(&cmd, false);
		strcpy(message, "SD MENU FAILED - USING BUILT-IN");
		message_timer = 240;
	}
#endif
	pin_guard_init(&pin_guard, rmode == &TVPal264Ds ? 50 : 60);
	if (sd_ok) {
		detect_fce_folders();
		if (!setup_defaults()) { strcpy(message,"CHECK SD - SETUP FAILED"); message_timer = 300; }
		games(-1, 0, false);
		FILE *mute = fopen(MUTE_FILE, "rb");
		if (mute) { music = false; fclose(mute); }
		pin_load(&pin_store, PIN_FILE);
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		load_padlayout();
#endif
	} else {
		pin_init_default(&pin_store);
	}
	build_system_tab();
	bool resume = load_state();
	if (tab != T_SYSTEM) lists[T_SYSTEM].sel = 0;
	if (resume) {
		if (!save_state(false)) {
			strcpy(message, "COULD NOT CLEAR RESUME FLAG");
			message_timer = 180;
		}
		title_held = read_held();
	}
	SYS_Report("menu240: scanned sys=%d sd=%d\n", lists[T_SYSTEM].n, sd_ok);

	if (CONF_GetProgressiveScan() > 0 && VIDEO_HaveComponentCable())
		prog_scan_warning = 1;
	if (!sd_ok) { tab = T_SYSTEM; snprintf(message, sizeof(message), "NO SD CARD"); message_timer = 240; }

	if (!power_req && !reset_req) {
		audio_init();
		SYS_Report("menu240: audio ok\n");
	}
#ifndef FORWARDER
	/* The resume flag also survives a power-off inside a game that hung, so it
	   only restores the row. It must never skip the title after a boot. The
	   Gecko build gets here only when a channel launch failed, with the menu
	   still in use, so it alone goes straight back to the list. */
	bool show_title = true;
#ifdef GECKO_BOOT
	show_title = !resume;
#endif
	if (show_title) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		if (!maybe_run_online_showcase())
#endif
		{
			bgm_allowed = false;
			bgm_stop();
			SYS_Report("menu240: title enter bgm=%d\n", bgm_is_playing());
			wait_for_start(false);
		}
		if (!resume && sd_ok && !power_req && !reset_req) tab = T_GAMES;
	}
#endif
	bgm_allowed = true;
	if (menu_bgm_should_play(0, bgm_allowed, sd_ok, music) && !power_req && !reset_req) bgm_start();
	SYS_Report("menu240: title exit bgm=%d\n", bgm_is_playing());
	held_prev = title_held;
	repeat_ctr = 0;
	wake_release = RELEASE_FRAMES;

	unsigned idle = 0;
	for (;;) {
		if (power_req) { save_state(false); shutdown_io(); SYS_ResetSystem(SYS_POWEROFF, 0, 0); }
		if (reset_req) {
			save_state(false);
			command_t cmd = {0};
			if (sd_ok && command_add(&cmd, "sd:/apps/" SELF_DIR "/boot.dol"))
				launch_dol(&cmd, false);
			shutdown_io();
			SYS_ResetSystem(SYS_HOTRESET, 0, 0);
		}

		#if !defined(FORWARDER) && !defined(GECKO_BOOT)
        static bool offered;
        if (offer_art && !offered && !wiilink_busy()) {
            offered=true;
            FILE *marker=fopen("sd:/menu240/art-offered","rb");
            if (marker) fclose(marker);
            else { art_dialog(); continue; }
        }
#endif
        pin_guard_tick(&pin_guard);
        if (power_arm_timer > 0) {
			if (!--power_arm_timer) power_arm_action = 0;
		}
		int held = read_held();
		if (screensaver(&idle)) {
			wake_release = RELEASE_FRAMES;
			continue;
		}
		int k = read_keys(held);
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		static bool popup_btn_prev = false;
		bool popup_btn_now = game_popup_manual_btn_held();
		bool popup_btn_down = !wake_release && popup_btn_now && !popup_btn_prev;
		popup_btn_prev = popup_btn_now;
#endif
		static int last_usb = 0;
		int nusb = usbpad_count();
		if (nusb != last_usb) {
			snprintf(message, sizeof(message), nusb > last_usb ? "USB CONTROLLER CONNECTED" : "USB CONTROLLER REMOVED");
			message_timer = 120;
			last_usb = nusb;
		}
		list_t *l = &lists[tab];
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
		bool on_game = (tab == T_GAMES && library >= 0 && library < CORES &&
		                l->n && l->e[l->sel].action == A_GAME);
		bool manual_popup = on_game && popup_btn_down;
		if (manual_popup) {
			/* Wiimote 1 also maps to K_B (or K_A when menu A/B swap is enabled).
			   Suppress menu navigation/actions on this frame so manual popup opens cleanly. */
			k = 0;
		}
#endif
		/* Confirm the highlighted row even if repeat fires on the same frame. */
		if (k & (K_A | K_B | K_SELECT)) k &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT);
		if (k & (K_UP | K_DOWN)) k &= ~(K_LEFT | K_RIGHT);
		int prev_sel = l->sel, prev_tab = tab;
		if (tab == T_GAMES && library >= 0 && l->n && (k & K_JUMP)) {
			l->sel = rail_jump(&game_rail, l->sel, l->e[l->sel].name[0], k);
			k &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT);
		}
		if (k & K_UP)    { if (l->n) l->sel = (l->sel + l->n - 1) % l->n; }
		if (k & K_DOWN)  { if (l->n) l->sel = (l->sel + 1) % l->n; }
		bool sys_cycled = false;
		if (tab == T_SYSTEM) {
			if ((k & (K_LEFT | K_RIGHT)) && l->n)
				sys_cycled = cycle_system_item(&l->e[l->sel], (k & K_RIGHT) ? 1 : -1);
		} else {
			if (k & K_LEFT)  { l->sel -= visible_rows(); if (l->sel < 0) l->sel = 0; }
			if (k & K_RIGHT) { l->sel += visible_rows(); if (l->sel >= l->n) l->sel = l->n ? l->n - 1 : 0; }
		}
		/* B cancels armed power/reboot before exiting System tab */
		if (tab == T_SYSTEM && power_arm_action && (k & K_B)) {
			power_arm_action = 0;
			power_arm_timer = 0;
			audio_play_sfx(SFX_CANCEL);
			k &= ~K_B;
		}
		if (l->sel != prev_sel) {
			power_arm_action = 0;
			power_arm_timer = 0;
		}
		tab = menu_view(tab, k);
		if (tab != prev_tab) {
			power_arm_action = 0;
			power_arm_timer = 0;
			if (tab == T_SYSTEM) lists[T_SYSTEM].sel = 0;
		}
		if (sys_cycled) {
			audio_play_sfx(SFX_SELECT);
		} else {
			audio_play_sfx(sfx_nav_sound(k, prev_sel, l->sel, prev_tab, tab,
			                             tab == T_GAMES && library >= 0, l->n > 0));
		}
		/* HOME never exits Scanline; Homebrew Channel and Wii Menu are PIN-gated inside System. */
		if (tab == prev_tab) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
			if (manual_popup) {
				audio_play_sfx(SFX_SELECT);
				run_game_action_popup(&l->e[l->sel]);
				popup_btn_prev = game_popup_manual_btn_held();
			} else
#endif
			if ((k & K_B) && tab == T_GAMES && library >= 0) games(active_folder ? library : library == ARCADE_TATE ? ARCADE : -1, 0, false);
#ifndef FORWARDER
			else if (menu_root_back_to_title(tab, library, active_folder, k)) {
				bg_update_cancel();
				audio_play_sfx(SFX_CANCEL);
				bgm_allowed = false;
				bgm_stop();
				SYS_Report("menu240: title enter bgm=%d\n", bgm_is_playing());
				wait_for_start(true);
				if (power_req || reset_req) continue;
				bgm_allowed = true;
				if (menu_bgm_should_play(0, bgm_allowed, sd_ok, music)) bgm_start();
				SYS_Report("menu240: title exit bgm=%d\n", bgm_is_playing());
				held_prev = title_held;
				repeat_ctr = 0;
				wake_release = RELEASE_FRAMES;
				idle = 0;
#if !defined(GECKO_BOOT)
				popup_btn_prev = game_popup_manual_btn_held();
#endif
				continue;
			}
#endif
			else if ((k & K_A) && l->n) {
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
				if (tab == T_GAMES && library >= 0 && library < CORES &&
				    l->e[l->sel].action == A_GAME &&
				    maybe_open_game_action_popup_on_a(&l->e[l->sel])) {
					popup_btn_prev = game_popup_manual_btn_held();
				} else
#endif
				do_action(&l->e[l->sel]);
			}
		}
		if (incomplete) {
			strcpy(message, "CHECK ROM FOLDER - SCAN INCOMPLETE");
			message_timer = 240;
			incomplete = 0;
		}

		bg_update_poll();
		wiilink_service();
		draw();
		flip();
	}
	return 0;
}
