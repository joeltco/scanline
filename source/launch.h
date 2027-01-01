#ifndef MENU240_LAUNCH_H
#define MENU240_LAUNCH_H
#include <stddef.h>
#include <stdint.h>

#define APP_BASE 0x91f00000u
#define LOADER_BASE 0x93300000u
/* Beyond the linked booter AND its 32K stack, below IOS. */
#define COMMAND_BASE 0x93310000u
#define COMMAND_SIZE 2048
#define GAME_FLAG (COMMAND_BASE + 0x1000u)
#define GAME_RELOAD 2u
#define RETURN_BASE 0x93340000u
#define RETURN_LIMIT 0x933d0000u
#define ROM_PATH 512
#define EXACT_ROOT "sd:/menu240/exact/"

/* Never allow a section to overwrite the staged file, loader, argv or IOS. */
static inline int launch_range_ok(uint32_t addr, uint32_t n)
{
	return (addr >= 0x80000100 && addr < 0x81800000 && n <= 0x81800000-addr) ||
	       (addr >= 0x90000000 && addr < APP_BASE && n <= APP_BASE-addr);
}

/* Append new systems to preserve saved selection indices. */
enum core { NES, SNES, GB, GENESIS, PSX, ARCADE, GAMEGEAR, NGP,
            PCE, SGX, SMS, A2600, A7800, LYNX, WSC, MSX, MSX2, A5200,
            WIIWARE, FDS, GBC, GBA, SEGACD, NGPC, PCFPS, ARCADE_TATE,
            HOMEBREW, CORES };
struct system_info { const char *name, *root, *dol, *ext, *tag; };
void detect_fce_folders(void);
extern const struct system_info systems[CORES];
typedef struct { char bytes[COMMAND_SIZE]; int length, count; } command_t;
int command_add(command_t *c, const char *s);
int wiiware_command(command_t *c, uint64_t tid);
int game_command(command_t *c, enum core core, const char *path);
typedef int (*rom_visitor)(const char *path, const char *title);
/* TATE has its own launch profile but is opened from Arcade. */
#define ROOT_LIBRARIES (CORES - 1)
extern const enum core game_order[ROOT_LIBRARIES];
/* Folder zero is the library root. Positive IDs follow the displayed order. */
const char *folder_name(enum core core, int folder);
void rom_display_name(char *out, size_t size, const char *path);
int rom_is_hack_filename(const char *name);
int setup_defaults(void);
const char *fps_missing(const char *path);
int scan_roms(enum core core, int folder, rom_visitor visit);
void migrate_game(int *core, int *folder, const char *path);
/* -1 malformed, 0 no argument slot, 1 libogc */
int executable_type(const uint8_t *image, size_t size);
#endif
