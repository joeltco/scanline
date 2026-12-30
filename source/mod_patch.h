#ifndef SCANLINE_MOD_PATCH_H
#define SCANLINE_MOD_PATCH_H

#include "launch.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MOD_CACHE_ROOT         "sd:/menu240/modcache"
#define MOD_PATCH_MAX_SIZE     (4u * 1024u * 1024u)
#define MOD_PATCH_MAX_ROM_SIZE (8u * 1024u * 1024u)
#define MOD_MAX_PATCHES        128

typedef enum {
	MOD_PATCH_FMT_NONE = 0,
	MOD_PATCH_FMT_IPS  = 1,
	MOD_PATCH_FMT_BPS  = 2,
} mod_patch_fmt_t;

typedef enum {
	MOD_PATCH_MATCH_NONE   = 0,
	MOD_PATCH_MATCH_FOLDER = 1,
	MOD_PATCH_MATCH_PREFIX = 2,
	MOD_PATCH_MATCH_EXACT  = 3,
} mod_patch_match_kind_t;

typedef struct {
	mod_patch_fmt_t format;
	uint32_t size;
	char sha256[65];
	uint32_t source_size;
	uint32_t target_size;
	uint32_t source_crc32;
	uint32_t target_crc32;
	uint32_t patch_crc32;
	bool has_crc32;
} mod_patch_info_t;

typedef struct {
	char path[ROM_PATH];
	char filename[64];
	char display_name[64];
	char game_folder[64];
	mod_patch_fmt_t format;
	uint32_t size;
	char sha256[65];
	uint32_t bps_source_crc32;
	bool bps_has_source_crc;
} mod_patch_entry_t;

typedef struct {
	mod_patch_entry_t *items;
	int count;
	int cap;
} mod_patch_index_t;

/* Format & checksum helpers */
const char *mod_patch_fmt_name(mod_patch_fmt_t fmt);
uint32_t mod_patch_crc32(const uint8_t *data, size_t len);

/* Strict IPS (PATCH..EOF) / BPS (BPS1 + CRC32) validation up to 4 MB. */
bool mod_patch_validate(const uint8_t *data, size_t len, mod_patch_info_t *info_out);

/* Pure in-memory soft-patching: NEVER modifies base_rom or stock ROM files on SD.
 * Allocates *out_buf (caller frees with free()) on success. */
bool mod_patch_apply(const uint8_t *base_rom, size_t base_len,
                     const uint8_t *patch_data, size_t patch_len,
                     uint8_t **out_buf, size_t *out_len,
                     char base_sha_out[65],
                     char patch_sha_out[65],
                     char patched_sha_out[65]);

/* Canonical ROM reading & normalization (read-only; supports raw files & .zip). */
bool mod_snes_has_copier_header(size_t len);
bool mod_genesis_has_smd_header(const uint8_t *buf, size_t len);
void mod_genesis_normalize_rom(uint8_t *buf, size_t *len_inout);
bool mod_rom_read_bytes_for_core(enum core core, const char *path,
                                 uint8_t **out_buf, size_t *out_len,
                                 char ext_out[16]);
bool mod_rom_read_canonical_for_core(enum core core, const char *path,
                                     uint8_t **out_buf, size_t *out_len,
                                     char ext_out[16]);
bool mod_patch_read_file(const char *path, uint8_t **out_buf, size_t *out_len,
                         mod_patch_info_t *info_out);

/* Supported sd:/patches/<system>/ slug across all 20 cartridge systems. */
const char *mod_patch_system_slug(enum core core);
bool mod_patch_system_dir(enum core core, char *out, size_t cap);

/* User patch index (discovers user-supplied .ips/.bps in sd:/patches/<system>/
 * including top-level files and 1-level <GameName>/ subfolders). */
void mod_patch_index_init(mod_patch_index_t *idx);
void mod_patch_index_free(mod_patch_index_t *idx);
int mod_patch_index_scan_dir(mod_patch_index_t *idx, const char *dir_path);
int mod_patch_index_scan_system(mod_patch_index_t *idx, enum core core);

/* Per-game matching: <GameName>/<mod>.ips|bps, <GameName> [Mod].ips|bps, <GameName>.ips|bps. */
mod_patch_match_kind_t mod_patch_match_game(const mod_patch_entry_t *entry,
                                            const char *game_title,
                                            const char *rom_path,
                                            char *mod_name_out,
                                            size_t mod_name_cap);
int mod_patch_filter_for_game(const mod_patch_index_t *all,
                              const char *game_title,
                              const char *rom_path,
                              int *matched_indices,
                              int max_out);
int mod_patch_find_for_rom(enum core core,
                           const char *game_title,
                           const char *rom_path,
                           mod_patch_index_t *idx_out,
                           int *matched_indices,
                           int max_out);

/* Soft-patch in RAM, write to isolated sd:/menu240/modcache/<system>/ (never
 * altering official base ROM), and build emulator command_t via game_command(). */
bool mod_patch_prepare_offline_launch(enum core core,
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
