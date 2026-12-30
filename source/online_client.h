#ifndef SCANLINE_ONLINE_CLIENT_H
#define SCANLINE_ONLINE_CLIENT_H

#include "online_store.h"
#include <bearssl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ONLINE_MAX_ROOMS      20
#define ONLINE_MAX_PLAYERS    2
#define ONLINE_TOKEN_MAX      96
#define ONLINE_ERR_MAX        64
#define ONLINE_DEFAULT_TIMEOUT_MS 4000

typedef struct {
    bool ok;
    char relay_host[64];
    uint16_t relay_udp_port;
    int active_rooms;
    int active_sessions;
    int rtt_ms;
} online_health_t;

typedef struct {
    bool present;
    char name[64];
    char format[8];      /* ips | bps */
    uint32_t size;
    char sha256[65];
    bool available;      /* host staged ephemeral relay copy in RAM */
} online_patch_meta_t;

typedef struct {
    char id[24];
    char code[8];
    char visibility[12];
    char system[12];
    char engine[32];
    char orientation[16];
    char bios_name[32];
    char bios_sha256[65];
    int input_bytes;
    char title[64];
    char rom_sha256[65];
    char base_rom_sha256[65];
    bool is_modded;
    online_patch_meta_t patch;
    char region[12];
    char video_timing[8];
    char mode[16];
    int delay;
    char state[16];      /* waiting | launching | in_game */
    int players;
    int max_players;
    char host_id[20];
    char host_handle[24];
    char host_tag[16];
    int host_color;
    int host_icon;
    int host_region;
    int ping_ms;
} online_room_summary_t;

typedef struct {
    int slot;
    char seat[4];        /* P1 | P2 */
    char player_id[20];
    char handle[24];
    char tag[16];
    char discriminator[8];
    int color;
    int icon;
    int region;
    bool ready;
    bool is_host;
    bool base_rom_verified;
    bool patch_synced;
} online_room_player_t;

typedef struct {
    char id[24];
    char code[8];
    char visibility[12];
    char system[12];
    char engine[32];
    char orientation[16];
    char bios_name[32];
    char bios_sha256[65];
    int input_bytes;
    char title[64];
    char rom_sha256[65];
    char base_rom_sha256[65];
    bool is_modded;
    online_patch_meta_t patch;
    char region[12];
    char video_timing[8];
    char mode[16];
    int delay;
    char seed[12];
    char state[16];
    int max_players;
    int player_count;
    online_room_player_t players[ONLINE_MAX_PLAYERS];
    bool has_launch;
    online_launch_t launch;
} online_room_detail_t;

typedef struct {
    char visibility[12]; /* public | private */
    char system[12];     /* nes | fds | snes | genesis | arcade | tate (defaults to nes) */
    char engine[32];     /* fceugx | snes9xgx | genplus-gx | fbalpha2012_* | mame2003_plus */
    char orientation[16];/* horizontal | tate */
    char bios_name[32];  /* optional Arcade BIOS filename (e.g. neogeo.zip) */
    char bios_sha256[65];/* optional Arcade BIOS SHA-256 */
    char title[64];
    char rom_sha256[65];
    char base_rom_sha256[65];
    bool is_modded;
    online_patch_meta_t patch;
    char region[12];
    char video_timing[8];/* ntsc | pal */
    char mode[16];       /* lockstep | rollback */
    int delay;           /* 0..8 */
} online_create_room_req_t;

typedef struct {
    bool is_mismatch;
    char expected_rom_sha256[65];
    char expected_base_rom_sha256[65];
    bool is_modded;
    online_patch_meta_t patch;
    char title[64];
    char system[12];
    char engine[32];
    char orientation[16];
    char bios_name[32];
    char bios_sha256[65];
} online_join_mismatch_t;

typedef struct {
    bool use_tls;
    char host[96];
    uint16_t port;
    char base_path[64];
    char access_token[ONLINE_TOKEN_MAX];
    int timeout_ms;
    int last_status;
    int last_rtt_ms;
    char last_error_code[32];
    char last_error_msg[ONLINE_ERR_MAX];
    bool net_started;
    const br_x509_trust_anchor *trust_anchors;
    size_t trust_anchor_count;
} online_client_t;

/* Parse http:// or https:// base URL into client. */
bool online_client_init(online_client_t *c, const char *server_url);
bool online_client_net_up(online_client_t *c, int timeout_ms);
void online_client_net_down(online_client_t *c);

/* Resolve relay host to numeric IPv4 string (passes through numeric IPv4 directly). */
bool online_client_resolve_ipv4(const char *host, char *out, size_t out_cap);

/* Protocol endpoints (server/PROTOCOL.md v1) */
bool online_client_health(online_client_t *c, online_health_t *out);
bool online_client_auth(online_client_t *c, const online_identity_t *id,
                        online_profile_t *profile_inout);
bool online_client_get_profile(online_client_t *c, online_profile_t *profile_out);
bool online_client_put_profile(online_client_t *c, online_profile_t *profile_inout);
bool online_client_heartbeat(online_client_t *c);

bool online_client_list_rooms(online_client_t *c, online_room_summary_t *out,
                              int max_rooms, int *count_out);
bool online_client_list_rooms_filtered(online_client_t *c, const char *filter,
                                       online_room_summary_t *out,
                                       int max_rooms, int *count_out);
bool online_client_list_rooms_ex(online_client_t *c, const char *system,
                                 const char *filter,
                                 online_room_summary_t *out,
                                 int max_rooms, int *count_out);
bool online_client_create_room(online_client_t *c, const online_create_room_req_t *req,
                               online_room_detail_t *out);
bool online_client_join_room(online_client_t *c, const char *room_id_or_code,
                             bool by_code, const char *rom_sha256,
                             online_room_detail_t *out,
                             online_join_mismatch_t *mismatch_out);
bool online_client_join_room_ex(online_client_t *c, const char *room_id_or_code,
                                bool by_code, const char *rom_sha256,
                                const char *base_rom_sha256,
                                online_room_detail_t *out,
                                online_join_mismatch_t *mismatch_out);
bool online_client_upload_room_patch(online_client_t *c, const char *room_id_or_code,
                                     const uint8_t *patch_data, size_t patch_len,
                                     online_room_detail_t *out);
bool online_client_download_room_patch(online_client_t *c, const char *room_id_or_code,
                                       uint8_t *out_buf, size_t max_cap,
                                       size_t *out_len);
bool online_client_confirm_room_patch(online_client_t *c, const char *room_id_or_code,
                                      const char *patched_rom_sha256,
                                      online_room_detail_t *out);
bool online_client_get_room(online_client_t *c, const char *room_id_or_code,
                            online_room_detail_t *out);
bool online_client_set_ready(online_client_t *c, const char *room_id_or_code,
                             bool ready, online_room_detail_t *out);
bool online_client_kick(online_client_t *c, const char *room_id_or_code,
                        int slot, online_room_detail_t *out);
bool online_client_leave(online_client_t *c, const char *room_id_or_code);

bool online_client_list_friends(online_client_t *c, online_friend_t *out,
                                int max_friends, int *count_out);
bool online_client_add_friend(online_client_t *c, const char *handle);
bool online_client_remove_friend(online_client_t *c, const char *player_id);

bool online_client_list_blocks(online_client_t *c, online_block_t *out,
                               int max_blocks, int *count_out);
bool online_client_add_block(online_client_t *c, const char *handle);
bool online_client_remove_block(online_client_t *c, const char *player_id);

/* Shared trust anchor accessor provided by github.c (or standalone anchors.h). */
const br_x509_trust_anchor *scanline_trust_anchors(size_t *count_out);

#endif
