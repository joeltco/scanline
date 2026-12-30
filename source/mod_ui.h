#ifndef SCANLINE_MOD_UI_H
#define SCANLINE_MOD_UI_H

#include "mod_patch.h"
#include <stdbool.h>
#include <stdint.h>

#define MOD_W            320
#define MOD_H            240
#define MOD_SAFE_X0      16
#define MOD_SAFE_X1      304
#define MOD_SAFE_Y0      16
#define MOD_SAFE_Y1      224
#define MOD_TATE_W       240
#define MOD_TATE_H       320
#define MOD_TATE_SAFE_X0 16
#define MOD_TATE_SAFE_X1 224
#define MOD_TATE_SAFE_Y0 16
#define MOD_TATE_SAFE_Y1 304

/* Input bits matching menu_nav.h K_* */
enum {
	MP_UP    = 1 << 0,
	MP_DOWN  = 1 << 1,
	MP_LEFT  = 1 << 2,
	MP_RIGHT = 1 << 3,
	MP_A     = 1 << 4,
	MP_B     = 1 << 5,
};

typedef struct {
	uint32_t *fb;         /* 320x240 pixel buffer (YUY2 on Wii, RGB888 when rgb_mode=true) */
	bool rgb_mode;
	bool rot90;           /* TATE portrait mode (240x320 -> 90 deg CCW into 320x240 XFB) */
	bool track_ui;
	int min_x, min_y, max_x, max_y; /* Physical 320x240 XFB bounds */
} mod_canvas_t;

typedef enum {
	GAME_POPUP_VIEW_ACTIONS = 0,
	GAME_POPUP_VIEW_MODS    = 1,
} game_popup_view_t;

typedef enum {
	GAME_ACT_PLAY = 0,
	GAME_ACT_MODS = 1,
	GAME_ACT_BACK = 2,
} game_action_id_t;

typedef enum {
	GAME_POPUP_RES_OPEN       = 0,
	GAME_POPUP_RES_PLAY_CLEAN = 1,
	GAME_POPUP_RES_PLAY_MOD   = 2,
	GAME_POPUP_RES_BACK       = 3,
} game_popup_result_t;

typedef struct {
	enum core core;
	char game_title[192];
	char rom_path[ROM_PATH];
	char system_tag[12];
	char detail[64];
	bool has_mods;          /* true when mod_patch_system_slug(core) != NULL */

	game_popup_view_t view;
	game_popup_result_t result;

	game_action_id_t actions[3];
	int action_count;
	int action_sel;

	mod_patch_index_t patches;
	int matched_idx[MOD_MAX_PATCHES];
	int matched_count;

	bool browse_all;
	int mod_sel;
	int mod_top;

	char chosen_patch_path[ROM_PATH];
	char chosen_mod_label[64];
} game_popup_t;

void mod_canvas_init(mod_canvas_t *c, uint32_t *fb, bool rgb_mode);
void mod_canvas_reset_bounds(mod_canvas_t *c);

bool game_popup_should_open_on_a(const game_popup_t *gp);
bool game_popup_should_open_on_a_for_rom(enum core core, const char *game_title,
                                         const char *rom_path, bool scan_sd);
void game_popup_init(game_popup_t *gp, enum core core, const char *game_title,
                     const char *rom_path, const char *detail, bool scan_sd);
void game_popup_refresh_matches(game_popup_t *gp);
void game_popup_free(game_popup_t *gp);
void game_popup_handle_input(game_popup_t *gp, int keys);
void game_popup_draw(const game_popup_t *gp, mod_canvas_t *c, bool dim_bg);

#endif
