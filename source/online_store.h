#ifndef SCANLINE_ONLINE_STORE_H
#define SCANLINE_ONLINE_STORE_H

#include "launch.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ONLINE_KEY_FILE      "sd:/menu240/online.key"
#define ONLINE_CFG_FILE      "sd:/menu240/online.cfg"
#define ONLINE_SOCIAL_FILE   "sd:/menu240/online_social.cfg"
#define ONLINE_HANDOFF_FILE  "sd:/menu240/netplay.cfg"
#define ONLINE_DEFAULT_URL   "https://ff3mmo.com/scanline"

#define ONLINE_TAG_MIN       3
#define ONLINE_TAG_MAX       10
#define ONLINE_MAX_ROMS_LIMIT 16384
#define ONLINE_MAX_SOCIAL    32
#define ONLINE_URL_MAX       192

enum {
    ONLINE_COLOR_GOLD = 0,
    ONLINE_COLOR_GREEN,
    ONLINE_COLOR_BLUE,
    ONLINE_COLOR_RED,
    ONLINE_COLOR_PURPLE,
    ONLINE_COLOR_CYAN,
    ONLINE_COLOR_ORANGE,
    ONLINE_COLOR_PINK,
    ONLINE_COLOR_COUNT
};

enum {
    ONLINE_ICON_CRT = 0,
    ONLINE_ICON_PAD,
    ONLINE_ICON_CART,
    ONLINE_ICON_STAR,
    ONLINE_ICON_BOLT,
    ONLINE_ICON_CROWN,
    ONLINE_ICON_COUNT
};

enum {
    ONLINE_REGION_USE = 0,
    ONLINE_REGION_USW,
    ONLINE_REGION_EU,
    ONLINE_REGION_JP,
    ONLINE_REGION_OTHER,
    ONLINE_REGION_COUNT
};

typedef struct {
    uint8_t seed[32];
    uint8_t pub[32];
    char pub_hex[65];
    bool key_loaded;
    bool key_on_sd;
} online_identity_t;

typedef struct {
    char player_id[20];
    char tag[16];
    char discriminator[8];
    char handle[24];
    int color;
    int icon;
    int region;
    bool profile_set;
    char server_url[ONLINE_URL_MAX];
} online_profile_t;

typedef struct {
    char player_id[20];
    char handle[24];
    char tag[16];
    char discriminator[8];
    int color;
    int icon;
    int region;
    char status[16];     /* online | in_lobby | in_game | offline */
    char room_id[24];
    char room_code[8];
    char title[64];
} online_friend_t;

typedef struct {
    char player_id[20];
    char handle[24];
    char tag[16];
    char discriminator[8];
} online_block_t;

typedef struct {
    online_friend_t friends[ONLINE_MAX_SOCIAL];
    int friend_count;
    online_block_t blocks[ONLINE_MAX_SOCIAL];
    int block_count;
} online_social_cache_t;

typedef struct {
    enum core core;
    char engine[32];
    char path[ROM_PATH];
    char title[96];
    char sha256[65];
    uint32_t size;
    uint8_t sha_state;   /* 0 = unhashed (lazy), 1 = hashed ok, 2 = hash failed */
} online_rom_entry_t;

typedef struct {
    online_rom_entry_t *items;
    int count;
    int cap;
    int *buckets;        /* open-addressed path hash table (item_idx + 1, 0 = empty) */
    int bucket_cap;
} online_rom_index_t;

/* Launch handoff parameters received from lobby server (strictly wired-in emulators only:
 * FCEUGX, SNES9XGX, GenPlusGX, and the 5 Arcade/TATE cores across 9 Horizontal+TATE slots). */
typedef struct {
    uint32_t session_id;
    char udp_token[36];
    int slot;
    char role[8];        /* host | guest */
    char room_code[8];
    char seed[12];       /* 8-hex */
    char rom_sha256[65]; /* effective (patched if modded) ROM SHA-256 */
    char base_rom_sha256[65]; /* clean base ROM SHA-256 */
    bool is_modded;
    char patch_name[64];
    char patch_format[8];
    char patch_sha256[65];
    char patch_path[ROM_PATH];
    bool patch_is_temp;
    char system[12];     /* nes | fds | snes | genesis | arcade | tate */
    char engine[32];     /* fceugx | snes9xgx | genplus-gx | fbalpha2012_* | mame2003_plus */
    char orientation[16];/* horizontal | tate */
    char bios_name[32];  /* optional BIOS zip name (e.g. neogeo.zip) */
    char bios_sha256[65];/* optional BIOS zip SHA-256 */
    int input_bytes;     /* 1 = NES/FDS, 2 = SNES/Genesis/Arcade/TATE 16-bit */
    char video_timing[8];/* ntsc | pal */
    int delay;           /* 0..8 */
    char mode[16];       /* lockstep | rollback */
    char relay_host[64]; /* IPv4 or hostname */
    uint16_t relay_udp_port;
    char title[64];
    char peer_handle[24];
} online_launch_t;

/* Enum <-> protocol string converters */
const char *online_color_name(int idx);
int online_color_from_name(const char *name);
const char *online_icon_name(int idx);
const char *online_icon_label(int idx);
int online_icon_from_name(const char *name);
const char *online_region_code(int idx);
const char *online_region_label(int idx);
int online_region_from_code(const char *code);

void online_hex_encode(const uint8_t *in, size_t len, char *out);
bool online_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_len);

/* Device Ed25519 keypair persistence (sd:/menu240/online.key) */
bool online_identity_load_or_create(online_identity_t *id, const char *key_path,
                                    const uint8_t *opt_seed);
bool online_identity_save(const online_identity_t *id, const char *key_path);

/* Profile & configurable server URL persistence (sd:/menu240/online.cfg) */
void online_profile_defaults(online_profile_t *p);
void online_profile_rebuild_handle(online_profile_t *p);
bool online_profile_load(online_profile_t *p, const char *cfg_path);
bool online_profile_save(const online_profile_t *p, const char *cfg_path);

/* Friends & blocks local cache (sd:/menu240/online_social.cfg) */
bool online_social_load(online_social_cache_t *sc, const char *path);
bool online_social_save(const online_social_cache_t *sc, const char *path);

/* NES, SNES, Genesis & Arcade/TATE ROM SHA-256 hashing (canonical bytes matching wired-in emulators) */
bool online_is_arcade_bios_zip(const char *name);
const char *online_arcade_engine_for_path(enum core core, const char *path);
const char *online_arcade_dol_for_engine(const char *system, const char *engine);
const char *online_engine_short_label(const char *engine);
bool online_rom_hash_file_for_core(enum core core, const char *path,
                                   char sha256_out[65], uint32_t *size_out);
bool online_rom_hash_file(const char *path, char sha256_out[65], uint32_t *size_out);
enum core online_infer_core_from_path(const char *path);
bool online_rom_entry_ensure_sha(online_rom_entry_t *e);
bool online_rom_resolve_entry(online_rom_entry_t *out, enum core core,
                              const char *path, const char *opt_title);
void online_rom_index_init(online_rom_index_t *idx);
void online_rom_index_free(online_rom_index_t *idx);
int online_rom_index_add_entry(online_rom_index_t *idx, enum core core,
                               const char *path, const char *opt_title);
int online_rom_index_scan_dir_for_core(online_rom_index_t *idx, enum core core,
                                       const char *dir_path, int max_depth);
int online_rom_index_scan_dir(online_rom_index_t *idx, const char *dir_path, int max_depth);
int online_rom_index_scan_nes(online_rom_index_t *idx);
int online_rom_index_scan_snes(online_rom_index_t *idx);
int online_rom_index_scan_genesis(online_rom_index_t *idx);
int online_rom_index_scan_arcade(online_rom_index_t *idx);
int online_rom_index_scan_tate(online_rom_index_t *idx);
int online_rom_index_scan_all_online(online_rom_index_t *idx);
const online_rom_entry_t *online_rom_index_find_sha_cached(const online_rom_index_t *idx,
                                                           enum core core,
                                                           bool any_core,
                                                           const char *sha256_hex);
const online_rom_entry_t *online_rom_index_match_room(const online_rom_index_t *idx,
                                                      enum core core,
                                                      const char *title_hint,
                                                      const char *sha256_hex,
                                                      bool full_scan);
const online_rom_entry_t *online_rom_index_find_sha(const online_rom_index_t *idx,
                                                    const char *sha256_hex);
const online_rom_entry_t *online_rom_index_find_sha_for_core(const online_rom_index_t *idx,
                                                             enum core core,
                                                             const char *sha256_hex);

/* Wired-in emulator launch handoffs (strictly FCEUGX, SNES9XGX, GenPlusGX, and 9 Arcade/TATE slots) */
bool online_build_fceugx_command(command_t *cmd, const char *rom_path,
                                 const online_launch_t *launch,
                                 const char *resolved_relay_ip);
bool online_build_snes9xgx_command(command_t *cmd, const char *rom_path,
                                   const online_launch_t *launch,
                                   const char *resolved_relay_ip);
bool online_build_genplusgx_command(command_t *cmd, const char *rom_path,
                                    const online_launch_t *launch,
                                    const char *resolved_relay_ip);
bool online_build_arcade_command(command_t *cmd, const char *rom_path,
                                 const online_launch_t *launch,
                                 const char *resolved_relay_ip);
bool online_build_netplay_command(command_t *cmd, const char *rom_path,
                                  const online_launch_t *launch,
                                  const char *resolved_relay_ip);
bool online_write_handoff_cfg(const char *path, const char *rom_path,
                              const online_launch_t *launch,
                              const char *resolved_relay_ip);

#endif
