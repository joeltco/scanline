#ifndef SCANLINE_ONLINE_PATCH_H
#define SCANLINE_ONLINE_PATCH_H

#include "launch.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ONLINE_PATCH_DIR          "sd:/patches/nes"
#define ONLINE_PATCH_SNES_DIR     "sd:/patches/snes"
#define ONLINE_PATCH_GENESIS_DIR  "sd:/patches/genesis"
#define ONLINE_PATCH_TEMP_IPS     "sd:/menu240/netplay_temp.ips"
#define ONLINE_PATCH_TEMP_BPS     "sd:/menu240/netplay_temp.bps"
#define ONLINE_MOD_CACHE_ROOT     "sd:/menu240/modcache"
#define ONLINE_PATCH_MAX_SIZE     (256u * 1024u)
#define OFFLINE_PATCH_MAX_SIZE    (4u * 1024u * 1024u)
#define ONLINE_PATCH_MAX_ROM_SIZE (8u * 1024u * 1024u)
#define ONLINE_MAX_PATCHES        128

typedef enum {
    ONLINE_PATCH_FMT_NONE = 0,
    ONLINE_PATCH_FMT_IPS  = 1,
    ONLINE_PATCH_FMT_BPS  = 2,
} online_patch_fmt_t;

typedef enum {
    ONLINE_PATCH_MATCH_NONE   = 0,
    ONLINE_PATCH_MATCH_FOLDER = 1,
    ONLINE_PATCH_MATCH_PREFIX = 2,
    ONLINE_PATCH_MATCH_EXACT  = 3,
} online_patch_match_kind_t;

typedef struct {
    online_patch_fmt_t format;
    uint32_t size;
    char sha256[65];
    uint32_t source_size;
    uint32_t target_size;
    uint32_t source_crc32;
    uint32_t target_crc32;
    uint32_t patch_crc32;
    bool has_crc32;
} online_patch_info_t;

typedef struct {
    char path[ROM_PATH];
    char filename[64];
    char display_name[64];
    char game_folder[64];
    online_patch_fmt_t format;
    uint32_t size;
    char sha256[65];
    uint32_t bps_source_crc32;
    bool bps_has_source_crc;
} online_patch_entry_t;

typedef struct {
    online_patch_entry_t *items;
    int count;
    int cap;
} online_patch_index_t;

/* Format helpers */
const char *online_patch_fmt_name(online_patch_fmt_t fmt);
online_patch_fmt_t online_patch_fmt_from_name(const char *name);

/* Standard IEEE 802.3 CRC32 (matches zlib / BPS spec) */
uint32_t online_patch_crc32(const uint8_t *data, size_t len);

/* Strict IPS (PATCH..EOF) / BPS (BPS1 + CRC32) validation.
 * online_patch_validate enforces ONLINE_PATCH_MAX_SIZE (256 KB) for online relay.
 * online_patch_validate_offline allows up to OFFLINE_PATCH_MAX_SIZE (4 MB) for local MODS. */
bool online_patch_validate_capped(const uint8_t *data, size_t len, size_t max_size,
                                  online_patch_info_t *info_out);
bool online_patch_validate(const uint8_t *data, size_t len, online_patch_info_t *info_out);
bool online_patch_validate_offline(const uint8_t *data, size_t len, online_patch_info_t *info_out);

/* Pure in-memory soft-patching: NEVER modifies base_rom or stock ROM files on SD.
 * Allocates *out_buf (caller frees with free()) on success and computes SHA-256 of
 * base ROM, patch, and patched ROM. */
bool online_patch_apply_capped(const uint8_t *base_rom, size_t base_len,
                               const uint8_t *patch_data, size_t patch_len,
                               size_t max_patch_size,
                               uint8_t **out_buf, size_t *out_len,
                               char base_sha_out[65],
                               char patch_sha_out[65],
                               char patched_sha_out[65]);
bool online_patch_apply(const uint8_t *base_rom, size_t base_len,
                        const uint8_t *patch_data, size_t patch_len,
                        uint8_t **out_buf, size_t *out_len,
                        char base_sha_out[65],
                        char patch_sha_out[65],
                        char patched_sha_out[65]);
bool online_patch_apply_offline(const uint8_t *base_rom, size_t base_len,
                                const uint8_t *patch_data, size_t patch_len,
                                uint8_t **out_buf, size_t *out_len,
                                char base_sha_out[65],
                                char patch_sha_out[65],
                                char patched_sha_out[65]);

/* Read raw .nes or first .nes entry inside .zip into malloc'd buffer (read-only). */
bool online_rom_read_bytes(const char *path, uint8_t **out_buf, size_t *out_len);

/* Generalized read-only ROM reader for any patchable core (extracts matching ext from .zip). */
bool online_rom_read_bytes_for_core(enum core core, const char *path,
                                    uint8_t **out_buf, size_t *out_len,
                                    char ext_out[16]);

/* Canonical SNES 512-byte SMC/SWC/FIG copier header check (matches SNES9XGX HeaderRemove). */
bool online_snes_has_copier_header(size_t len);

/* Canonical Genesis 512-byte SMD copier header check & 16 KB block deinterleave
 * (matches Genesis Plus GX core/loadrom.c). */
bool online_genesis_has_smd_header(const uint8_t *buf, size_t len);
void online_genesis_normalize_rom(uint8_t *buf, size_t *len_inout);

/* Read ROM bytes normalized to canonical form (strips 512B copier header for SNES;
 * strips 512B SMD header + deinterleaves 16 KB blocks / byte-swapped dumps for Genesis). */
bool online_rom_read_canonical_for_core(enum core core, const char *path,
                                        uint8_t **out_buf, size_t *out_len,
                                        char ext_out[16]);

/* Read a validated patch file (online <= 256 KB, offline <= 4 MB) into malloc'd buffer. */
bool online_patch_read_file_capped(const char *path, size_t max_size,
                                   uint8_t **out_buf, size_t *out_len,
                                   online_patch_info_t *info_out);
bool online_patch_read_file(const char *path, uint8_t **out_buf, size_t *out_len,
                            online_patch_info_t *info_out);
bool online_patch_read_file_offline(const char *path, uint8_t **out_buf, size_t *out_len,
                                    online_patch_info_t *info_out);

/* High-level file helper: reads ROM + patch read-only, soft-patches in RAM, outputs all 3 SHA-256s. */
bool online_patch_compute_hashes_for_core(enum core core,
                                          const char *rom_path, const char *patch_path,
                                          char base_sha_out[65],
                                          char patch_sha_out[65],
                                          char patched_sha_out[65],
                                          online_patch_info_t *info_out);
bool online_patch_compute_hashes(const char *rom_path, const char *patch_path,
                                 char base_sha_out[65],
                                 char patch_sha_out[65],
                                 char patched_sha_out[65],
                                 online_patch_info_t *info_out);

/* Sanitize a patch basename (strictly no path separators, ends with .ips/.bps). */
bool online_patch_sanitize_name(const char *in, char *out, size_t cap);

/* Write validated patch bytes atomically (for temp netplay or optional save to sd:/patches/nes/). */
bool online_patch_write_file(const char *path, const uint8_t *data, size_t len);

/* Ensure sd:/patches/ and sd:/patches/<system>/ exist. */
const char *online_patch_system_slug(enum core core);
bool online_patch_system_dir(enum core core, char *out, size_t cap);
void online_patch_ensure_system_dir(enum core core);
void online_patch_ensure_dirs(void);

/* User patch index (auto-discovers user-supplied .ips/.bps in sd:/patches/<system>/
 * including both top-level files and 1-level <GameName>/ subfolders). */
void online_patch_index_init(online_patch_index_t *idx);
void online_patch_index_free(online_patch_index_t *idx);
int online_patch_index_scan_dir_capped(online_patch_index_t *idx, const char *dir_path,
                                       size_t max_patch_size);
int online_patch_index_scan_dir(online_patch_index_t *idx, const char *dir_path);
int online_patch_index_scan_system(online_patch_index_t *idx, enum core core);
int online_patch_index_scan_nes(online_patch_index_t *idx);
int online_patch_index_scan_snes(online_patch_index_t *idx);
int online_patch_index_scan_genesis(online_patch_index_t *idx);
int online_patch_count_all_systems(void);
const online_patch_entry_t *online_patch_index_find_sha(const online_patch_index_t *idx,
                                                        const char *sha256_hex);

/* Per-game patch matching: matches <GameName>/<mod>.ips|bps, <GameName> [ModName].ips|bps,
 * and <GameName>.ips|bps. */
online_patch_match_kind_t online_patch_match_game(const online_patch_entry_t *entry,
                                                  const char *game_title,
                                                  const char *rom_path,
                                                  char *mod_name_out,
                                                  size_t mod_name_cap);
int online_patch_filter_for_game(const online_patch_index_t *all,
                                 const char *game_title,
                                 const char *rom_path,
                                 int *matched_indices,
                                 int max_out);
int online_patch_find_for_rom(enum core core,
                              const char *game_title,
                              const char *rom_path,
                              online_patch_index_t *idx_out,
                              int *matched_indices,
                              int max_out);

/* Offline soft-patch launch helper: soft-patches in RAM, writes to isolated
 * sd:/menu240/modcache/<system>/ (never altering official base ROM), builds wired-in
 * emulator command_t via game_command(). */
bool online_patch_prepare_offline_launch(enum core core,
                                         const char *base_rom_path,
                                         const char *patch_path,
                                         const char *game_title,
                                         const char *mod_label,
                                         command_t *cmd_out,
                                         char cached_rom_out[ROM_PATH],
                                         char base_sha_out[65],
                                         char patch_sha_out[65],
                                         char patched_sha_out[65],
                                         char err_out[64]);

#endif
