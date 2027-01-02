#ifndef SCANLINE_ONLINE_UI_H
#define SCANLINE_ONLINE_UI_H

#include "online_client.h"
#include "online_patch.h"
#include "online_store.h"
#include <stdbool.h>
#include <stdint.h>

#define ONLINE_W            320
#define ONLINE_H            240
#define ONLINE_SAFE_X0      16
#define ONLINE_SAFE_X1      304
#define ONLINE_SAFE_Y0      16
#define ONLINE_SAFE_Y1      224
#define ONLINE_TATE_W       240
#define ONLINE_TATE_H       320
#define ONLINE_TATE_SAFE_X0 16
#define ONLINE_TATE_SAFE_X1 224
#define ONLINE_TATE_SAFE_Y0 16
#define ONLINE_TATE_SAFE_Y1 304

/* Extended input bits for Online UI (lower 11 bits match menu_nav.h K_*). */
enum {
    OK_UP     = 1 << 0,
    OK_DOWN   = 1 << 1,
    OK_LEFT   = 1 << 2,
    OK_RIGHT  = 1 << 3,
    OK_A      = 1 << 4,
    OK_B      = 1 << 5,
    OK_TABL   = 1 << 6,
    OK_TABR   = 1 << 7,
    OK_HOME   = 1 << 8,
    OK_ZL     = 1 << 9,
    OK_ZR     = 1 << 10,
    OK_PLUS   = 1 << 11,  /* [+] HOST / SAVE */
    OK_MINUS  = 1 << 12,  /* [-] DEL */
    OK_ONE    = 1 << 13,  /* [1] CODE / BLOCKS */
    OK_TWO    = 1 << 14,  /* [2] KICK */
};

typedef enum {
    ONLINE_TAB_ROOMS   = 0,
    ONLINE_TAB_LOBBIES = 0, /* compatibility alias */
    ONLINE_TAB_CHAT    = 1,
    ONLINE_TAB_ONLINE  = 2,
    ONLINE_TAB_FRIENDS = 3,
    ONLINE_TAB_PROFILE = 4,
} online_tab_t;

typedef enum {
    ONLINE_SCR_LOBBIES = 0,
    ONLINE_SCR_WAITING = 1,
    ONLINE_SCR_TAG_SETUP = 2,
    ONLINE_SCR_PAUSE = 3,
} online_screen_t;

typedef enum {
    ONLINE_POPUP_NONE = 0,
    ONLINE_POPUP_CODE = 1,
    ONLINE_POPUP_HOST = 2,
    ONLINE_POPUP_ADD_FRIEND = 3,
    ONLINE_POPUP_PATCH_PICKER = 4,
    ONLINE_POPUP_HOST_PATCH = 5,
    ONLINE_POPUP_QUICKCHAT = 6,
    ONLINE_POPUP_OSK = 7,
} online_popup_t;

typedef enum {
    ONLINE_SYS_ALL     = 0,
    ONLINE_SYS_NES     = 1,
    ONLINE_SYS_SNES    = 2,
    ONLINE_SYS_GENESIS = 3,
    ONLINE_SYS_ARCADE  = 4,
    ONLINE_SYS_TATE    = 5,
    ONLINE_SYS_COUNT   = 6,
} online_sys_filter_t;

typedef enum {
    ONLINE_FILTER_ALL = 0,
    ONLINE_FILTER_CLASSIC = 1,
    ONLINE_FILTER_MODDED = 2,
} online_mod_filter_t;

typedef enum {
    ONLINE_TAG_FOCUS_GRID = 0,
    ONLINE_TAG_FOCUS_COLOR = 1,
    ONLINE_TAG_FOCUS_ICON = 2,
    ONLINE_TAG_FOCUS_REGION = 3,
} online_tag_focus_t;

typedef struct {
    uint32_t *fb;         /* 320x240 pixel buffer (YUY2 on Wii, RGB888 when rgb_mode=true) */
    bool rgb_mode;
    bool rot90;           /* TATE portrait mode (240x320 -> 90 deg CCW into 320x240 XFB) */
    bool track_ui;
    int min_x, min_y, max_x, max_y; /* Physical 320x240 XFB bounds */
} online_canvas_t;

/* --------------------- Stage 6: Game Action Popup & Per-Game Mods Picker --- */

typedef enum {
    GAME_POPUP_VIEW_ACTIONS = 0,
    GAME_POPUP_VIEW_MODS    = 1,
} game_popup_view_t;

typedef enum {
    GAME_ACT_PLAY        = 0,
    GAME_ACT_MODS        = 1,
    GAME_ACT_PLAY_ONLINE = 2,
    GAME_ACT_BACK        = 3,
} game_action_id_t;

typedef enum {
    GAME_POPUP_RES_OPEN        = 0,
    GAME_POPUP_RES_PLAY_CLEAN  = 1,
    GAME_POPUP_RES_PLAY_MOD    = 2,
    GAME_POPUP_RES_PLAY_ONLINE = 3,
    GAME_POPUP_RES_HOST_MOD    = 4,
    GAME_POPUP_RES_BACK        = 5,
} game_popup_result_t;

typedef struct {
    enum core core;
    char game_title[192];
    char rom_path[ROM_PATH];
    char system_tag[12];
    char detail[64];
    bool has_mods;          /* true when online_patch_system_slug(core) != NULL */
    bool has_online;        /* true when netplay-enabled (NES, SNES, Genesis, Arcade, TATE) */

    game_popup_view_t view;
    game_popup_result_t result;

    game_action_id_t actions[4];
    int action_count;
    int action_sel;

    online_patch_index_t patches;
    int matched_idx[ONLINE_MAX_PATCHES];
    int matched_count;

    bool browse_all;
    int mod_sel;
    int mod_top;

    char chosen_patch_path[ROM_PATH];
    char chosen_mod_label[64];
} game_popup_t;

typedef struct {
    char title[64];
    char peer_tag[24];
    char mode_label[24];  /* e.g. "2P CO-OP" */
    char net_label[24];   /* e.g. "ROLLBACK 2F" or "LOCKSTEP 2F" */
    int ping_ms;
    int desync_count;
    int loss_tenths;      /* e.g. 0 -> "0.0%" */
    int sel;              /* 0..3 */
    bool exit_confirm_open;
    bool friend_added;
    bool peer_blocked;
} online_pause_state_t;

typedef struct {
    online_screen_t screen;
    online_tab_t tab;
    online_popup_t popup;

    online_identity_t identity;
    online_profile_t profile;
    online_social_cache_t social;
    online_rom_index_t roms;
    online_patch_index_t patches;         /* sd:/patches/nes/ */
    online_patch_index_t snes_patches;    /* sd:/patches/snes/ */
    online_patch_index_t genesis_patches; /* sd:/patches/genesis/ */
    int total_sd_patches;                 /* valid offline patches across all sd:/patches/<sys>/ */
    online_client_t client;

    bool sd_ok;
    bool connected;
    bool authenticated;
    int server_ping_ms;
    char pad_label[16];     /* "USB PAD", "GC PAD", "WII PAD" */

    /* Lobbies state */
    bool tate_ui;                              /* true whenever active view is rotated 240x320 TATE */
    bool entered_from_tate;                    /* true when opened from Scanline TATE menu / game popup */
    online_sys_filter_t sys_filter;            /* Unified dynamic system filter (ALL/NES/SNES/GEN/ARC/TATE) */
    online_mod_filter_t mod_filter;
    online_room_summary_t rooms[ONLINE_MAX_ROOMS];
    int room_count;
    int room_sel;
    int room_top;

    /* Friends / Blocks tab state */
    bool show_blocks;
    int social_sel;
    int social_top;

    /* Waiting room state */
    online_room_detail_t active_room;
    bool in_room;
    char active_rom_path[ROM_PATH];
    char active_patch_path[ROM_PATH];
    bool active_patch_is_temp;
    bool base_rom_verified;
    bool rom_verified;
    bool host_patch_save_to_sd;
    unsigned poll_ticks;

    /* Tag setup (Screen 3) state */
    char edit_tag[16];
    int edit_color;
    int edit_icon;
    int edit_region;
    online_tag_focus_t tag_focus;
    int grid_r, grid_c;

    /* 4-char Code Entry popup */
    char code_buf[8];
    int code_r, code_c;

    /* Host Game popup */
    int host_row;          /* 0=game, 1=patch, 2=vis, 3=mode, 4=delay, 5=create */
    int host_rom_idx;
    int host_patch_idx;    /* -1 = NONE (Classic), >=0 = index in patches_for_core */
    bool host_rom_locked;  /* true when opened from a specific game's PLAY ONLINE */
    bool host_patch_locked;/* true when opened from a specific game's MODS -> HOST MOD */
    online_rom_entry_t host_locked_rom; /* exact resolved ROM when host_rom_locked */
    bool host_private;
    bool host_rollback;
    int host_delay;

    /* User Patch Picker popup (sd:/patches/nes/) */
    int patch_picker_sel;  /* 0 = NONE, 1..patches.count */
    int patch_picker_top;

    /* Add Friend popup */
    char friend_buf[24];
    int friend_r, friend_c;

    /* Pause preview/overlay state (Screen 4) */
    online_pause_state_t pause;

    /* Scanline Lounge v1 state (Announcements, IRC Chat, Online Roster, Quick-Chat, OSK) */
    char lounge_announcement[ONLINE_LOUNGE_ANN_MAX];
    lounge_ring_t lobby_chat;
    lounge_ring_t room_chat;
    lounge_player_t online_players[ONLINE_LOUNGE_MAX_ONLINE];
    int online_player_count;
    int online_sel;
    int online_top;
    lounge_mute_list_t mute_list;

    bool chat_on_room;          /* false = #lobby, true = #room:<id> */
    bool chat_focus_history;    /* true when D-pad scrolled into chat history */
    int  chat_sel;              /* selected visible message index when chat_focus_history */
    int  chat_scroll;           /* lines scrolled up from bottom (0 = pinned to newest) */
    int  chat_unread;           /* unread messages arrived while away from CHAT tab */
    char chat_input[ONLINE_LOUNGE_TEXT_MAX];
    int  chat_cursor;           /* cursor offset in chat_input */
    int  chat_typing_cooldown;  /* frames to defer background poll while actively typing */

    int  quickchat_sel;
    int  osk_r, osk_c;
    bool osk_shift;
    unsigned lounge_poll_ticks;

    /* Toast / status message */
    char toast[64];
    int toast_timer;
    bool toast_is_err;

    /* Launch handoff output when server returns launch block */
    bool launch_ready;
    command_t launch_cmd;
    char launch_rom_path[ROM_PATH];

    unsigned frame;
    bool exit_requested;
} online_ui_t;

/* Canvas helpers (usable on Wii YUY2 XFB and host RGB888 tests) */
void online_canvas_init(online_canvas_t *c, uint32_t *fb, bool rgb_mode);
void online_canvas_reset_bounds(online_canvas_t *c);

/* Core state machine & renderers */
void online_ui_init(online_ui_t *ui, bool sd_ok, const char *pad_label);
void online_ui_set_tate_mode(online_ui_t *ui, bool tate_ui);
void online_ui_free(online_ui_t *ui);
void online_ui_begin_tag_edit(online_ui_t *ui);
void online_ui_open_host_for_rom(online_ui_t *ui, const char *rom_path);
void online_ui_open_host_for_rom_and_patch(online_ui_t *ui, const char *rom_path,
                                           const char *patch_path);
void online_ui_open_host_for_game(online_ui_t *ui, enum core core, const char *title,
                                  const char *rom_path, const char *patch_path);
int online_ui_host_visible_rows(const online_ui_t *ui, int out_rows[6]);
const online_rom_entry_t *online_ui_host_active_rom(const online_ui_t *ui);
void online_ui_set_toast(online_ui_t *ui, const char *msg, bool is_err, int frames);

/* Dynamic filter pills, orientation state & room visibility helpers */
bool online_ui_is_rot90(const online_ui_t *ui);
const char *online_ui_sys_pill_label(online_sys_filter_t f);
int online_ui_build_dynamic_pills(const online_ui_t *ui, int out_filters[ONLINE_SYS_COUNT]);
bool online_ui_reconcile_filters(online_ui_t *ui);
int online_ui_visible_rooms(const online_ui_t *ui, int *out_indices);

/* Stage 6: Game Action Popup & Per-Game Mods Picker */
bool game_popup_core_has_online(enum core core);
bool game_popup_should_open_on_a(const game_popup_t *gp);
bool game_popup_should_open_on_a_for_rom(enum core core, const char *game_title,
                                         const char *rom_path, bool scan_sd);
void game_popup_init(game_popup_t *gp, enum core core, const char *game_title,
                     const char *rom_path, const char *detail, bool scan_sd);
void game_popup_refresh_matches(game_popup_t *gp);
void game_popup_free(game_popup_t *gp);
void game_popup_handle_input(game_popup_t *gp, int keys);
void game_popup_draw(const game_popup_t *gp, online_canvas_t *c, bool dim_bg);

/* Connect/auth/refresh against configured lobby server (non-blocking bounded) */
bool online_ui_connect_and_refresh(online_ui_t *ui);
void online_ui_refresh_rooms(online_ui_t *ui);
void online_ui_refresh_friends(online_ui_t *ui);
void online_ui_poll_waiting_room(online_ui_t *ui);
void online_ui_poll_lounge(online_ui_t *ui);
void online_ui_lounge_heartbeat(online_ui_t *ui);
bool online_ui_send_chat_line(online_ui_t *ui, const char *raw_line, bool allow_network);
bool online_ui_autocomplete_chat(online_ui_t *ui);
bool online_ui_is_typing(const online_ui_t *ui);

/* Word-wrap chat text across multiple lines for 240p CHAT window */
int online_ui_wrap_chat_lines(const char *text, int first_max_w, int cont_max_w,
                              char out_lines[][ONLINE_LOUNGE_TEXT_MAX], int max_out);

/* Pure input step (returns true if a network action was performed or state changed) */
void online_ui_handle_input(online_ui_t *ui, int keys, bool allow_network);

/* Render current screen (+ active popup) strictly within 16px CRT safe bounds */
void online_ui_draw(const online_ui_t *ui, online_canvas_t *c);
void online_ui_draw_host_popup_only(const online_ui_t *ui, online_canvas_t *c);

/* Standalone Screen 4 renderer (Online Pause + Exit Confirmation modal) */
void online_draw_pause_screen(const online_pause_state_t *ps, online_canvas_t *c,
                              bool draw_sample_backdrop);

/* Utility: populate realistic preview data for offline/visual tests */
void online_ui_load_demo_state(online_ui_t *ui);
void online_ui_load_demo_mod_state(online_ui_t *ui, const char *which);
void online_ui_load_demo_snes_state(online_ui_t *ui, const char *which);
void online_ui_load_demo_genesis_state(online_ui_t *ui, const char *which);
void online_ui_load_demo_arcade_state(online_ui_t *ui, const char *which);
void online_ui_load_demo_tate_state(online_ui_t *ui, const char *which);
void online_ui_load_demo_horiz_dynamic_state(online_ui_t *ui);
void online_ui_load_demo_lounge_state(online_ui_t *ui, const char *which);

#endif
