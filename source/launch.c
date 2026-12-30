/* !!! HARD RULE — 240p CRT ONLY — READ RULES_240P_CRT.md FIRST !!!
 * NEVER disable true 240p, deflicker-off, GCT video patches, IOS251/fakemote
 * Xbox USB input or the Scanline in-game pause overlay. Fix the conflict.
 */
#include "launch.h"
#include "wiiware.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>
#include <ctype.h>

/* Presentation order is independent of the IDs stored in last.txt. */
const enum core game_order[ROOT_LIBRARIES] = {
	NES, FDS, SNES, GB, GBC, GBA, GENESIS, SEGACD, SMS, GAMEGEAR, PSX, WIIWARE,
	ARCADE, PCFPS, HOMEBREW, NGPC, NGP, PCE, SGX, WSC, A2600, A5200, A7800, LYNX, MSX, MSX2
};

#define FCEU_DOL "sd:/apps/fceugx/boot.dol"
#define VBA_DOL "sd:/apps/vbagx/boot.dol"
#define GEN_DOL "sd:/apps/genplus-gx/boot.dol"
#define NGP_DOL "sd:/apps/retroarch-ngp/mednafen_ngp_libretro_wii.dol"

#define FCE_ROOT "sd:/fceugx/roms/"
static char nes_root[ROM_PATH] = FCE_ROOT "NES";
static char fds_root[ROM_PATH] = FCE_ROOT "FDS";

/* Prefer standard paths. Recognize a single legacy folder by suffix. */
void detect_fce_folders(void)
{
	const char *suffix[] = {" NES Rom Pack", " Family Disk System Rom Set"};
	char *roots[] = {nes_root, fds_root};
	for (int i=0;i<2;i++) {
		struct stat st;
		if (!stat(roots[i], &st)) continue;
		DIR *dir = opendir(FCE_ROOT);
		if (!dir) return;
		struct dirent *entry;
		char found[ROM_PATH] = "";
		while ((entry = readdir(dir))) {
			const char *name = entry->d_name;
			size_t n = strlen(name), k = strlen(suffix[i]);
			if (*name == '.' || n <= k || strcasecmp(name+n-k, suffix[i])) continue;
			if (*found || n + sizeof FCE_ROOT > sizeof found) { found[0]=0; break; }
			strcpy(found, FCE_ROOT);
			strcat(found, name);
		}
		closedir(dir);
		if (*found && !stat(found, &st) && S_ISDIR(st.st_mode)) strcpy(roots[i],found);
	}
}

const struct system_info systems[CORES] = {
	[NES] = {"NINTENDO (NES)", nes_root, FCEU_DOL, "|nes|unf|unif|zip|7z|", "NES"},
	[FDS] = {"FAMICOM DISK SYSTEM", fds_root, FCEU_DOL, "|fds|zip|7z|", "FDS"},
	[SNES] = {"SUPER NINTENDO", "sd:/snes9xgx/roms", "sd:/apps/snes9xgx/boot.dol", "|sfc|smc|fig|swc|zip|7z|", "SNES"},
	[GB] = {"GAME BOY", "sd:/vbagx/roms/GB", VBA_DOL, "|gb|sgb|zip|7z|", "GB"},
	[GBC] = {"GAME BOY COLOR", "sd:/vbagx/roms/GBC", VBA_DOL, "|gbc|zip|7z|", "GBC"},
	[GBA] = {"GAME BOY ADVANCE", "sd:/vbagx/roms/GBA", VBA_DOL, "|gba|zip|7z|", "GBA"},
	[GENESIS] = {"SEGA GENESIS", "sd:/genplus/roms", GEN_DOL, "|gen|md|smd|zip|bin|", "MD"},
	[SEGACD] = {"SEGA CD", "sd:/genplus/roms/Sega CD", GEN_DOL, "|cue|iso|bin|", "CD"},
	[PSX] = {"PLAYSTATION", "sd:/wiisxrx/isos", "sd:/apps/WiiStation_Ver3.2/boot.dol", "|cue|iso|img|chd|pbp|bin|", "PS1"},
	[ARCADE_TATE] = {"ARCADE / TATE", "sd:/roms/arcade/TATE", NULL, "|zip|", "TATE"},
	[ARCADE] = {"ARCADE", "sd:/roms/arcade", NULL, "|zip|", "ARC"},
	[GAMEGEAR] = {"SEGA GAME GEAR", "sd:/roms/gamegear", "sd:/apps/retroarch-gamegear/genesis_plus_gx_libretro_wii.dol", "|gg|sms|zip|", "GG"},
	[NGPC] = {"NEO GEO POCKET COLOR", "sd:/roms/ngp/Color", NGP_DOL, "|ngc|ngpc|npc|zip|", "NGPC"},
	[NGP] = {"NEO GEO POCKET", "sd:/roms/ngp/Mono", NGP_DOL, "|ngp|zip|", "NGP"},
	[PCE] = {"TURBOGRAFX-16", "sd:/roms/pce", "sd:/apps/retroarch-pce/mednafen_supergrafx_libretro_wii.dol", "|pce|zip|", "PCE"},
	[SGX] = {"SUPERGRAFX", "sd:/roms/sgx", "sd:/apps/retroarch-pce/mednafen_supergrafx_libretro_wii.dol", "|pce|zip|", "SGX"},
	[SMS] = {"SEGA MASTER SYSTEM", "sd:/roms/sms", "sd:/apps/retroarch-sms/genesis_plus_gx_libretro_wii.dol", "|sms|zip|", "SMS"},
	[A2600] = {"ATARI 2600", "sd:/roms/a2600", "sd:/apps/retroarch-a2600/stella2014_libretro_wii.dol", "|a26|zip|", "2600"},
	[A7800] = {"ATARI 7800", "sd:/roms/a7800", "sd:/apps/retroarch-a7800/prosystem_libretro_wii.dol", "|a78|zip|", "7800"},
	[LYNX] = {"ATARI LYNX", "sd:/roms/lynx", "sd:/apps/retroarch-lynx/handy_libretro_wii.dol", "|lnx|zip|", "LYNX"},
	[WSC] = {"WONDERSWAN COLOR", "sd:/roms/wsc", "sd:/apps/retroarch-wsc/mednafen_wswan_libretro_wii.dol", "|wsc|zip|", "WSC"},
	[MSX] = {"MICROSOFT MSX", "sd:/roms/msx", "sd:/apps/retroarch-msx/bluemsx_libretro_wii.dol", "|rom|zip|", "MSX"},
	[MSX2] = {"MICROSOFT MSX2", "sd:/roms/msx2", "sd:/apps/retroarch-msx2/bluemsx_libretro_wii.dol", "|rom|zip|", "MSX2"},
	[A5200] = {"ATARI 5200", "sd:/roms/a5200", "sd:/apps/retroarch-a5200/atari800_libretro_wii.dol", "|a52|zip|", "5200"},
	[WIIWARE] = {"WIIWARE 240P", NULL, GECKO_DOL, NULL, "240P"},
	[PCFPS] = {"DOS / PC FPS", "sd:/roms/pcfps", NULL, "|wad|m3u|pak|wl6|sod|ini|grp|", "FPS"},
	[HOMEBREW] = {"HOMEBREW", "sd:/apps", NULL, "|dol|elf|", "HBW"},
};

int command_add(command_t *c, const char *s)
{
	size_t len = strlen(s) + 1;
	if (!*s || len >= sizeof(c->bytes) - c->length) return 0;
	memcpy(c->bytes + c->length, s, len);
	c->length += len;
	c->bytes[c->length] = 0;
	c->count++;
	return 1;
}

int wiiware_command(command_t *c, uint64_t tid)
{
	const channel_t *game = channel_by_tid(tid);
	return game && command_add(c, GECKO_DOL) && command_add(c, game->id);
}

#define TATE_APP "sd:/apps/retroarch-arcade-tate/"
#define ARCADE_APP "sd:/apps/retroarch-arcade/"
static const struct { const char *folder, *dol, *tate; } arcade[] = {
	{"cps1", ARCADE_APP "fbalpha2012_cps1_libretro_wii.dol", TATE_APP "fbalpha2012_cps1_libretro_wii.dol"},
	{"cps2", ARCADE_APP "fbalpha2012_cps2_libretro_wii.dol", TATE_APP "fbalpha2012_cps2_libretro_wii.dol"},
	{"neogeo", ARCADE_APP "fbalpha2012_neogeo_libretro_wii.dol", NULL},
	{"classic", ARCADE_APP "fbalpha2012_libretro_wii.dol", TATE_APP "fbalpha2012_libretro_wii.dol"},
	{"mame", ARCADE_APP "mame2003_plus_libretro_wii.dol", TATE_APP "mame2003_plus_libretro_wii.dol"},
};
#define ARCADE_COUNT (sizeof(arcade) / sizeof(arcade[0]))

#define PCFPS_APP "sd:/apps/retroarch-pcfps/"
static const struct { const char *folder, *dol; } pcfps[] = {
	{"prboom", PCFPS_APP "prboom_libretro_wii.dol"},
	{"quake",  PCFPS_APP "tyrquake_libretro_wii.dol"},
	{"wolf3d", PCFPS_APP "ecwolf_libretro_wii.dol"},
	{"blood",  PCFPS_APP "nblood_libretro_wii.dol"},
	{"duke3d", PCFPS_APP "eduke32_libretro_wii.dol"},
	{"sw",     PCFPS_APP "voidsw_libretro_wii.dol"},
};
#define PCFPS_COUNT (sizeof(pcfps) / sizeof(pcfps[0]))

static const struct { const char *dir, *title; } homebrew_known[] = {
	{"dcss-wii", "Dungeon Crawl Stone Soup"},
};
#define HOMEBREW_KNOWN_COUNT (sizeof(homebrew_known) / sizeof(homebrew_known[0]))

static int homebrew_dir_ok(const char *name)
{
	if (!*name || *name == '.' || strstr(name, "..") || strlen(name) > 128) return 0;
	for (const char *p = name; *p; p++) {
		unsigned char c = (unsigned char)*p;
		if (c < 32 || c > 126 || c == '/' || c == '\\') return 0;
	}
	return 1;
}

static int homebrew_excluded(const char *dir)
{
	static const char *const prefixes[] = {
		"menu240", "retroarch", "fceugx", "snes9xgx", "vbagx", "genplus",
		"wiistation", "wiisx", "gecko", "usbloader", "usb-loader",
		"wiiflow", "priiloader", "d2x", "yawm", "wiilink",
		"homebrew_browser", "homebrew browser", "wiixplorer",
		"nintendont", "bootmii", "hackmii", "syscheck", "cleanrip",
		"savegame", "anytitle", "wiimod", "wadmanager", "gcmm",
		"cfg-loader", "cios", "ios236", "homebrew_channel", "open_shop_channel"
	};
	for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
		if (!strncasecmp(dir, prefixes[i], strlen(prefixes[i]))) return 1;
	}
	return 0;
}

static int pcfps_rel(const char *s)
{
	if (!*s || *s == '/' || strstr(s, "..") || strlen(s) > 192) return 0;
	for (const char *p = s; *p; p++) {
		unsigned char c = (unsigned char)*p;
		if (c < 32 || c > 126 || c == '\\') return 0;
	}
	return 1;
}

static int arcade_zip(const char *name)
{
	static const char *const bios[] = {"neogeo.zip", "qsound.zip", "qsound_hle.zip", "namco51.zip", "namco54.zip"};
	for (size_t i=0; i<sizeof(bios)/sizeof(bios[0]); i++)
		if (!strcasecmp(name, bios[i])) return 0;
	size_t n = strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
	return n && n <= 64 && !strcasecmp(name+n, ".zip");
}

int game_command(command_t *c, enum core core, const char *path)
{
	if ((unsigned)core >= CORES || core == WIIWARE || strncmp(path, "sd:/", 4)) return 0;
	/* GX searches by substring. Keep the original path in the menu and
	   bookmark, substituting the isolated copy only in the launch argv. */
	char isolated[ROM_PATH];
	if (core == NES || core == FDS || core == SNES || core == GB || core == GBC || core == GBA) {
		if (snprintf(isolated, sizeof(isolated), EXACT_ROOT "%s", path+4) >= sizeof(isolated)) return 0;
		FILE *f = fopen(isolated, "rb");
		if (f) { fclose(f); path = isolated; }
	}
	const char *slash = strrchr(path, '/');
	char dir[ROM_PATH];
	if (!slash || !slash[1] || strlen(path) >= sizeof(dir)) return 0;
	/* Genesis Plus concatenates directly. GX and WiiStation insert their own slash. */
	size_t n = slash - path + (core == GENESIS || core == SEGACD);
	memcpy(dir, path, n);
	dir[n] = 0;
	const char *dol = systems[core].dol;
	if (core == ARCADE || core == ARCADE_TATE) {
		if (!arcade_zip(slash+1)) return 0;
		for (size_t i=0; i<ARCADE_COUNT; i++) {
			char expected[ROM_PATH];
			snprintf(expected, sizeof(expected), "%s/%s", systems[core].root, arcade[i].folder);
			if (!strcmp(dir, expected)) dol = core == ARCADE_TATE ? arcade[i].tate : arcade[i].dol;
		}
		if (!dol) return 0;
	} else if (core == PCFPS) {
		size_t rlen = strlen(systems[core].root);
		if (strncmp(path, systems[core].root, rlen) || path[rlen] != '/' || !pcfps_rel(path+rlen+1)) return 0;
		for (size_t i=0; i<PCFPS_COUNT; i++) {
			size_t flen = strlen(pcfps[i].folder);
			if (!strncmp(path+rlen+1, pcfps[i].folder, flen) && path[rlen+1+flen] == '/')
				dol = pcfps[i].dol;
		}
		if (!dol) return 0;
	} else if (core == HOMEBREW) {
		size_t rlen = strlen(systems[core].root);
		if (strncmp(path, systems[core].root, rlen) || path[rlen] != '/') return 0;
		const char *rel = path + rlen + 1;
		const char *sub = strchr(rel, '/');
		if (!sub || sub == rel || strchr(sub + 1, '/')) return 0;
		size_t dlen = (size_t)(sub - rel);
		if (dlen > 128) return 0;
		char appdir[129];
		memcpy(appdir, rel, dlen);
		appdir[dlen] = 0;
		if (!homebrew_dir_ok(appdir) || homebrew_excluded(appdir)) return 0;
		if (strcasecmp(sub + 1, "boot.dol") && strcasecmp(sub + 1, "boot.elf")) return 0;
		return command_add(c, path);
	}
	return command_add(c, dol) && command_add(c, dir) && command_add(c, slash + 1);
}

static int allowed(enum core core, const char *name)
{
	const char *dot = strrchr(name, '.');
	if (!dot || !dot[1]) return 0;
	size_t n = strlen(++dot);
	for (const char *s = systems[core].ext; *s; s++)
		if (*s == '|' && !strncasecmp(s+1, dot, n) && s[n+1] == '|') return 1;
	return 0;
}

/* No-Intro suffixes belong to the path. Keep disc identifiers and any
   descriptive parentheses before the first metadata group. */
static int metadata(const char *s)
{
	static const char *const regions[] = {
		"USA", "World", "Europe", "Japan", "Australia", "Canada", "Hong Kong",
		"Asia", "Korea", "France", "Germany", "Spain", "Italy", "Brazil",
		"Netherlands", "Taiwan", "Sweden", "UK", "U", "E", "J"
	};
	for (unsigned i=0; i<sizeof(regions)/sizeof(*regions); ++i) {
		size_t n = strlen(regions[i]);
		if (!strncasecmp(s, regions[i], n) && (s[n]==',' || s[n]==')')) return 1;
	}
	return !strncasecmp(s,"Rev ",4) || !strncasecmp(s,"Rev-",4) ||
	       (tolower((unsigned char)s[0])=='v' && isdigit((unsigned char)s[1])) ||
	       !strncasecmp(s,"SGB Enhanced)",13) || !strncasecmp(s,"GB Compatible)",14) ||
	       !strncasecmp(s,"Un-Working Designs)",19) ||
	       (isalpha((unsigned char)s[0]) && isalpha((unsigned char)s[1]) &&
	        (s[2]==',' || s[2]==')'));
}

void rom_display_name(char *out, size_t size, const char *path)
{
	if (!size) return;
	const char *p = strrchr(path,'/');
	p = p ? p+1 : path;
	const char *end = strrchr(p,'.');
	if (!end) end = p+strlen(p);
	int tags = 0;
	size_t n = 0;
	while (p<end && n+1<size) {
		if (*p==' ' && p[1]=='(') {
			const char *close = strchr(p+2,')');
			if (close && close<end && (tags || metadata(p+2)) &&
			    strncasecmp(p+2,"Disc ",5) && strncasecmp(p+2,"Disk ",5) &&
			    strncasecmp(p+2,"Side ",5)) {
				tags = 1;
				p = close+1;
				continue;
			}
		}
		if (*p==' ' && tolower((unsigned char)p[1])=='v' && isdigit((unsigned char)p[2])) {
			const char *v = p+2;
			while (v<end && (isdigit((unsigned char)*v) || *v=='.')) ++v;
			if (v==end) break;
		}
		unsigned char c = (unsigned char)*p++;
		if ((c & 0xc0) == 0x80) continue;
		out[n++] = c < 128 ? c : (c==0xc3 && (unsigned char)*p==0xa9 ? 'e' : '?');
	}
	out[n] = 0;
	/* Multi-region cartridges sometimes list both titles. */
	char *alias = strstr(out," ~ ");
	if (!alias) return;
	static const char *const western[] = {
		"Bare Knuckle", "FZ Senki", "JuJu Densetsu", "Raiden Densetsu",
		"Senjou no Ookami", "Tatsujin", "G-Sonic", "GG Aleste", "GG Shinobi"
	};
	for (unsigned i=0; i<sizeof(western)/sizeof(*western); ++i)
		if (!strncmp(out, western[i], strlen(western[i]))) {
			memmove(out, alias+3, strlen(alias+3)+1);
			break;
		}
	alias = strstr(out," ~ ");
	if (alias) *alias = 0;
}

static int is_tag_delim(unsigned char c)
{
	return c == 0 || c == ')' || c == ']' || c == ' ' || c == ',' ||
	       c == '-' || c == '_' || c == '.' || c == ':' || c == '+' || c == '/';
}

/* Hide loose pre-patched [hack]/(Hack)/[Romhack]/[h1] ROM clutter from the main
   library without hash-locking official or user-dumped titles. Official titles
   containing the word "hack" outside tags and [T+...] translations stay visible. */
int rom_is_hack_filename(const char *name)
{
	if (!name || !*name) return 0;
	const char *slash = strrchr(name, '/');
	const char *p = slash ? slash + 1 : name;
	while (*p) {
		if (*p == '(' || *p == '[') {
			char open = *p;
			char close = (open == '(') ? ')' : ']';
			const char *q = p + 1;
			while (*q == ' ' || *q == '\t') q++;
			const char *end = strchr(q, close);
			if (!end) break;
			size_t len = (size_t)(end - q);
			if (len >= 4 && !strncasecmp(q, "hack", 4)) {
				unsigned char next = (len > 4) ? (unsigned char)q[4] : 0;
				if (is_tag_delim(next) || isdigit(next)) return 1;
			}
			if (len >= 7 && !strncasecmp(q, "romhack", 7)) {
				unsigned char next = (len > 7) ? (unsigned char)q[7] : 0;
				if (is_tag_delim(next) || isdigit(next)) return 1;
			}
			if (len >= 8 && (!strncasecmp(q, "rom hack", 8) || !strncasecmp(q, "rom-hack", 8))) {
				unsigned char next = (len > 8) ? (unsigned char)q[8] : 0;
				if (is_tag_delim(next) || isdigit(next)) return 1;
			}
			/* GoodTools hack codes inside square brackets: [h1], [h2C], [hM04], [hFFE], [hI], [hIR] */
			if (open == '[' && len >= 2 && (q[0] == 'h' || q[0] == 'H')) {
				if (isdigit((unsigned char)q[1])) return 1;
				if (len >= 3 && (q[1] == 'm' || q[1] == 'M') && isdigit((unsigned char)q[2])) return 1;
				if (len == 4 && !strncasecmp(q, "hffe", 4)) return 1;
				if ((len == 2 && !strncasecmp(q, "hi", 2)) ||
				    (len == 3 && !strncasecmp(q, "hir", 3))) return 1;
			}
			p = end + 1;
			continue;
		}
		p++;
	}
	return 0;
}

static int present(const char *path);

static int walk(enum core core, char *path, int depth, rom_visitor visit)
{
	if (depth > 24) return -1;
	DIR *d = opendir(path);
	if (!d) return -1;
	size_t base = strlen(path);
	int status = 0, cues = 0;
	struct dirent *de;
	/* All disc folders use one CUE per disc. Don't list audio/data tracks. */
	if (core == SEGACD || core == PSX) {
		while ((de = readdir(d))) {
			const char *ext = strrchr(de->d_name, '.');
			if (ext && !strcasecmp(ext, ".cue")) { cues = 1; break; }
		}
		rewinddir(d);
	}
	for (;;) {
		errno = 0;
		de = readdir(d);
		if (!de) { if (errno) status = -1; break; }
		const char *name = de->d_name;
		if (*name == '.' || !strncasecmp(name, "[BIOS]", 6)) continue;
		if (rom_is_hack_filename(name)) continue;
		if (core >= PCE && core <= A5200 && strstr(name, "(Program)")) continue;
		if (core == GAMEGEAR && !strcasecmp(name, "X-Terminator (Europe) (v2.1) (Program) (Unl).zip")) continue;
		if ((core == NGP || core == NGPC) && !strcasecmp(name, "PP-AA01 - Pusher - Program - Hontai Controller Gawa (Japan).zip")) continue;
		/* These two EverDrive dumps contain only raw peripheral/RAM data. */
		if (core == NES && (!strcasecmp(name, "Game Master Kid (Unknown) (Proto) (RAM) (Unl).zip") ||
		                    !strcasecmp(name, "Game Master Kid (Unknown) (Proto) (Unl).zip"))) continue;
		if (base + 2 + strlen(name) > ROM_PATH) { status = -1; continue; }
		path[base] = '/';
		strcpy(path + base + 1, name);
		int dir = 0;
#ifdef _DIRENT_HAVE_D_STAT
		dir = S_ISDIR(de->d_stat.st_mode);
#else
#ifdef DT_DIR
		dir = de->d_type == DT_DIR;
		if (de->d_type == DT_UNKNOWN)
#endif
		{
			struct stat st;
			if (stat(path, &st)) { status = -1; continue; }
			dir = S_ISDIR(st.st_mode);
		}
#endif
		if (dir) {
			/* Keep physical NES paths for saves and exact copies, but merge
			   the regional and revision directories into one alphabetical list. */
			if (core == NES && !depth && strcasecmp(name, "US") &&
			    strcasecmp(name, "Europe") && strcasecmp(name, "Japan") &&
			    strcasecmp(name, "Revisions")) continue;
			if (core == GENESIS || core == FDS) continue;
			if (walk(core, path, depth+1, visit)) status = -1;
		} else if (allowed(core, name) &&
#ifdef _DIRENT_HAVE_D_STAT
		           S_ISREG(de->d_stat.st_mode) && de->d_stat.st_size > 0 &&
#else
		           present(path) &&
#endif
		           !(cues && !strcasecmp(strrchr(name,'.'), ".bin"))) {
			if (!visit(path, NULL)) { status = -1; break; }
		}
	}
	path[base] = 0;
	closedir(d);
	return status;
}

/* Existing curated maps stay authoritative, including intentional omissions. */
static int arcade_dropins(enum core core, const char *filter, rom_visitor visit)
{
	for (size_t i=0; i<ARCADE_COUNT; i++) {
		const char *folder=arcade[i].folder;
		const char *category=!strcmp(folder,"mame") ? "classic" : folder;
		if ((core==ARCADE_TATE && !arcade[i].tate) || (filter && strcmp(filter,category))) continue;
		char dir[ROM_PATH];
		snprintf(dir,sizeof(dir),"%s/%s",systems[core].root,folder);
		DIR *d=opendir(dir);
		if (!d) {
			if (errno==ENOENT) continue;
			return -1;
		}
		struct dirent *entry;
		while ((entry=readdir(d))) {
			const char *name=entry->d_name;
			if (!arcade_zip(name)) continue;
			char path[ROM_PATH], title[68];
			if (snprintf(path,sizeof(path),"%s/%s",dir,name)>=sizeof(path)) continue;
#ifdef _DIRENT_HAVE_D_STAT
			if (!S_ISREG(entry->d_stat.st_mode) || !entry->d_stat.st_size) continue;
#else
			struct stat st;
			if (stat(path,&st) || !S_ISREG(st.st_mode) || !st.st_size) continue;
#endif
			snprintf(title,sizeof(title),"%.*s",(int)strlen(name)-4,name);
			if (!visit(path,title)) { closedir(d); return -1; }
		}
		closedir(d);
	}
	return 0;
}

static int scan_arcade(enum core core, const char *filter, rom_visitor visit)
{
	FILE *f = fopen(core == ARCADE_TATE ? "sd:/menu240/arcade-tate-titles.tsv" :
	                "sd:/menu240/arcade-titles.tsv", "r");
	if (!f) return errno==ENOENT ? arcade_dropins(core,filter,visit) : -1;
	char line[272], path[ROM_PATH];
	int status = 0;
	while (fgets(line, sizeof(line), f)) {
		if (!strchr(line, '\n') && !feof(f)) {
			int ch;
			do ch = fgetc(f); while (ch != EOF && ch != '\n');
			status = -1;
			continue;
		}
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#') continue;
		char *title = strchr(line, '\t');
		if (!title) { status = -1; continue; }
		*title++ = 0;
		if (!arcade_zip(line) || !*title || strlen(title) >= 192 || strchr(title, '\t')) {
			status = -1;
			continue;
		}
		size_t i;
		for (i=0; i<ARCADE_COUNT; i++) {
			struct stat st;
			if (core == ARCADE_TATE && !arcade[i].tate) continue;
			snprintf(path, sizeof(path), "%s/%s/%s", systems[core].root, arcade[i].folder, line);
			if (!stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0) break;
		}
		if (i == ARCADE_COUNT) { status = -1; continue; }
		const char *category = !strcmp(arcade[i].folder, "mame") ? "classic" : arcade[i].folder;
		if (filter && strcmp(filter, category)) continue;
		if (!visit(path, title)) { status = -1; break; }
	}
	if (ferror(f)) status = -1;
	fclose(f);
	return status;
}

typedef struct { const char *name, *dir; } folder_t;
static const folder_t hardware[] = {
	{"All Arcade",NULL}, {"Classics","classic"}, {"Capcom CPS-1","cps1"},
	{"Capcom CPS-2","cps2"}, {"Neo Geo","neogeo"}
};
#define FOLDERS(a) {a, sizeof(a)/sizeof(*a)}
static const struct { const folder_t *items; int count; } categories[CORES] = {
	[ARCADE] = FOLDERS(hardware)
};

const char *folder_name(enum core core, int folder)
{
	if ((unsigned)core >= CORES || folder < 1 || folder > categories[core].count) return NULL;
	return categories[core].items[folder-1].name;
}

static int below(const char *path, const char *dir)
{
	size_t n = strlen(dir);
	return !strncmp(path, dir, n) && path[n] == '/';
}

/* Restore both the original combined libraries and pre-cleanup folder IDs. */
void migrate_game(int *core, int *folder, const char *path)
{
	if (*core == NES && below(path, systems[FDS].root)) *core = FDS;
	if (*core == GB) *core = below(path, systems[GBA].root) ? GBA :
	                         below(path, systems[GB].root) ? GB : GBC;
	if (*core == GENESIS && below(path, systems[SEGACD].root)) *core = SEGACD;
	if (*core == NGP && below(path, systems[NGPC].root)) *core = NGPC;
	if (*core == ARCADE) { *folder = 1; return; }
	if (*core == NES || *core == FDS || *core == GBC) *folder = 0;
}

#include "fps_defaults.h"
#define FPS_ROOT "sd:/roms/pcfps/"
#define COUNT_OF(a) (sizeof(a)/sizeof((a)[0]))

static int present(const char *path)
{
	struct stat st;
	return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
}

static const char *find_cfg_line(const char *buf, const char *needle)
{
	size_t nlen = strlen(needle);
	const char *p = buf;
	while ((p = strstr(p, needle)) != NULL) {
		int start_ok = (p == buf || p[-1] == '\n');
		char after = p[nlen];
		int end_ok = (after == '\0' || after == '\n' || after == '\r');
		if (start_ok && end_ok) return p;
		p += 1;
	}
	return NULL;
}

/* Auto-migrate old shipped v2.3.x arcade CRT viewport defaults to exact 1:1
 * 224-in-240 centering (height=224, y=8) without wiping custom user settings. */
static int migrate_arcade_cfg(const char *path, int tate)
{
	static char buf[16384], out[16896];
	FILE *f = fopen(path, "rb");
	if (!f) return 1;
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	int extra = fgetc(f);
	fclose(f);
	if (n == 0 || extra != EOF) return 1;
	buf[n] = '\0';

	if (!find_cfg_line(buf, "rgui_menu_theme_preset = \"sd:/menu240/scanline240.cfg\"") ||
	    !find_cfg_line(buf, "video_fullscreen_y = \"240\""))
		return 1;

	size_t out_len = 0;
	if (!tate) {
		const char *ar = find_cfg_line(buf, "aspect_ratio_index = \"0\"");
		if (!ar || strstr(buf, "custom_viewport_")) return 1;
		const char *old_ar = "aspect_ratio_index = \"0\"";
		const char *new_ar = "aspect_ratio_index = \"23\"";
		const char *nl = strstr(buf, "\r\n") ? "\r\n" : "\n";
		char vp[160];
		int vplen = snprintf(vp, sizeof(vp),
			"custom_viewport_width = \"640\"%s"
			"custom_viewport_height = \"224\"%s"
			"custom_viewport_x = \"0\"%s"
			"custom_viewport_y = \"8\"%s",
			nl, nl, nl, nl);
		if (vplen <= 0 || (size_t)vplen >= sizeof(vp)) return 1;

		const char *ov = find_cfg_line(buf, "input_overlay_enable = \"false\"");
		size_t old_ar_len = strlen(old_ar), new_ar_len = strlen(new_ar);
		size_t pre_len = (size_t)(ar - buf);
		size_t rest_off = pre_len + old_ar_len;
		if (ov && ov >= buf + rest_off) {
			size_t mid_len = (size_t)(ov - (buf + rest_off));
			size_t tail_len = n - (size_t)(ov - buf);
			if (pre_len + new_ar_len + mid_len + (size_t)vplen + tail_len >= sizeof(out))
				return 1;
			memcpy(out + out_len, buf, pre_len); out_len += pre_len;
			memcpy(out + out_len, new_ar, new_ar_len); out_len += new_ar_len;
			memcpy(out + out_len, buf + rest_off, mid_len); out_len += mid_len;
			memcpy(out + out_len, vp, (size_t)vplen); out_len += (size_t)vplen;
			memcpy(out + out_len, ov, tail_len); out_len += tail_len;
		} else {
			size_t tail_len = n - rest_off;
			int need_nl = (n > 0 && buf[n - 1] != '\n');
			size_t nllen = need_nl ? strlen(nl) : 0;
			if (pre_len + new_ar_len + tail_len + nllen + (size_t)vplen >= sizeof(out))
				return 1;
			memcpy(out + out_len, buf, pre_len); out_len += pre_len;
			memcpy(out + out_len, new_ar, new_ar_len); out_len += new_ar_len;
			memcpy(out + out_len, buf + rest_off, tail_len); out_len += tail_len;
			if (need_nl) { memcpy(out + out_len, nl, nllen); out_len += nllen; }
			memcpy(out + out_len, vp, (size_t)vplen); out_len += (size_t)vplen;
		}
	} else {
		const char *vy = find_cfg_line(buf, "custom_viewport_y = \"0\"");
		if (!vy ||
		    !find_cfg_line(buf, "aspect_ratio_index = \"23\"") ||
		    !find_cfg_line(buf, "custom_viewport_width = \"640\"") ||
		    !find_cfg_line(buf, "custom_viewport_height = \"224\"") ||
		    !find_cfg_line(buf, "custom_viewport_x = \"0\""))
			return 1;
		const char *old_vy = "custom_viewport_y = \"0\"";
		const char *new_vy = "custom_viewport_y = \"8\"";
		size_t pre_len = (size_t)(vy - buf);
		size_t old_len = strlen(old_vy), new_len = strlen(new_vy);
		size_t tail_len = n - (pre_len + old_len);
		if (pre_len + new_len + tail_len >= sizeof(out)) return 1;
		memcpy(out + out_len, buf, pre_len); out_len += pre_len;
		memcpy(out + out_len, new_vy, new_len); out_len += new_len;
		memcpy(out + out_len, vy + old_len, tail_len); out_len += tail_len;
	}
	out[out_len] = '\0';

	char tmp[ROM_PATH];
	if (snprintf(tmp, sizeof(tmp), "%s.scanline-new", path) >= (int)sizeof(tmp))
		return 0;
	f = fopen(tmp, "wb");
	if (!f) return 0;
	int failed = (fwrite(out, 1, out_len, f) != out_len);
	if (fflush(f) || fclose(f) || failed) {
		remove(tmp);
		return 0;
	}
	if (rename(tmp, path) != 0) {
		(void)remove(path);
		if (rename(tmp, path) != 0) {
			remove(tmp);
			return 0;
		}
	}
	return 1;
}

int setup_defaults(void)
{
	struct stat st;
	int ok = 1;
	for (size_t i=0; i<COUNT_OF(fps_dirs); i++) {
		const char *dir = fps_dirs[i];
		char resolved[ROM_PATH];
		/* Keep new subfolders inside a detected legacy library as well. */
		const char *base = !strncmp(dir, EXACT_ROOT, sizeof(EXACT_ROOT)-1)
		                 ? dir + sizeof(EXACT_ROOT)-1 : dir+4;
		const size_t prefix = sizeof(FCE_ROOT)-1-4;
		if (!strncmp(base, FCE_ROOT+4, prefix)) {
			const char *leaf = base+prefix;
			const char *root = !strncmp(leaf,"NES",3) ? nes_root :
			                   !strncmp(leaf,"FDS",3) ? fds_root : NULL;
			if (root && (!leaf[3] || leaf[3]=='/')) {
				if (snprintf(resolved,sizeof resolved,"%.*s%s%s",(int)(base-dir),dir,
				             root+4,leaf+3) >= (int)sizeof resolved) { ok=0; continue; }
				dir = resolved;
			}
		}
		if (stat(dir, &st)) {
			if (errno != ENOENT || mkdir(dir, 0777)) ok = 0;
		} else if (!S_ISDIR(st.st_mode)) ok = 0;
	}
	for (size_t i=0; i<COUNT_OF(fps_defaults); i++) {
		const char *path = fps_defaults[i].path;
		if (!stat(path, &st)) continue;
		if (errno != ENOENT) { ok = 0; continue; }
		char tmp[ROM_PATH];
		snprintf(tmp, sizeof(tmp), "%s.scanline-new", path);
		if (!stat(tmp, &st) || errno != ENOENT) { ok = 0; continue; }
		FILE *f = fopen(tmp, "wb");
		if (!f) { ok = 0; continue; }
		int failed = fputs(fps_defaults[i].text, f) < 0;
		if (fclose(f) || failed || !stat(path, &st) || errno != ENOENT || rename(tmp,path)) {
			remove(tmp);
			ok = 0;
		}
	}
	if (!migrate_arcade_cfg(ARCADE_APP "retroarch.cfg", 0)) ok = 0;
	if (!migrate_arcade_cfg(TATE_APP "retroarch.cfg", 1)) ok = 0;
	return ok;
}

static const char *const expansions[][3] = {
	{"prboom/SIGIL.m3u","sigil.wad","DOOM.WAD"},
	{"prboom/Nerve.m3u","nerve.wad","DOOM2.WAD"},
	{"prboom/Deathkings.m3u","HEXDD.WAD","HEXEN.WAD"}
};

static const char *companion(const char *path, const char *file)
{
	static char msg[40];
	char full[ROM_PATH];
	const char *base = strrchr(path,'/');
	if (!base || snprintf(full,sizeof(full),"%.*s%s",(int)(base-path+1),path,file) >= sizeof(full))
		return "INVALID FPS PATH";
	if (present(full)) return NULL;
	snprintf(msg,sizeof(msg),"MISSING %.28s",file);
	return msg;
}

const char *fps_missing(const char *path)
{
	if (strncmp(path,FPS_ROOT,sizeof(FPS_ROOT)-1)) return "INVALID FPS PATH";
	const char *rel = path + sizeof(FPS_ROOT)-1;
	const char *error;
	for (size_t i=0; i<COUNT_OF(expansions); i++)
		if (!strcasecmp(rel,expansions[i][0]))
			for (int j=1; j<=2; j++)
				if ((error=companion(path,expansions[i][j]))) return error;
	if (!strncasecmp(rel,"blood/",6)) {
		const char *files[] = {"BLOOD.RFF","SOUNDS.RFF","GUI.RFF","SURFACE.DAT","VOXEL.DAT"};
		for (size_t i=0; i<COUNT_OF(files); i++)
			if ((error=companion(path,files[i]))) return error;
		for (int i=0; i<=17; i++) {
			char art[16];
			snprintf(art,sizeof(art),"TILES%03d.ART",i);
			if ((error=companion(path,art))) return error;
		}
		if (!strcasecmp(rel,"blood/CRYPTIC.INI")) {
			const char *extra[] = {"CPART07.AR_","CPART15.AR_","CPSL.MAP","CPBB01.MAP","CPBB02.MAP","CPBB03.MAP","CPBB04.MAP"};
			for (size_t i=0; i<COUNT_OF(extra); i++)
				if ((error=companion(path,extra[i]))) return error;
			for (int i=1; i<=9; i++) {
				char map[16];
				snprintf(map,sizeof(map),"CP%02d.MAP",i);
				if ((error=companion(path,map))) return error;
			}
		}
	}
	if (!strncasecmp(rel,"quake/",6) && !present(FPS_ROOT "quake/id1/pak0.pak"))
		return "MISSING quake/id1/pak0.pak";
	if (!strncasecmp(rel,"wolf3d/",7) && strrchr(rel,'.')) {
		const char *names[] = {"audiohed","audiot","gamemaps","maphead","vgadict","vgagraph","vgahead"};
		for (size_t i=0; i<COUNT_OF(names); i++) {
			char file[24];
			snprintf(file,sizeof(file),"%s%.4s",names[i],strrchr(rel,'.'));
			if ((error=companion(path,file))) return error;
		}
	}
	command_t cmd = {0};
	if (!game_command(&cmd,PCFPS,path)) return "INVALID FPS PATH";
	if (!present(cmd.bytes)) {
		static char msg[40];
		snprintf(msg,sizeof(msg),"MISSING %.28s",strrchr(cmd.bytes,'/')+1);
		return msg;
	}
	return NULL;
}

static int scan_pcfps(rom_visitor visit)
{
	FILE *f = fopen("sd:/menu240/pcfps-titles.tsv", "r");
	int seen[COUNT_OF(catalog)] = {0};
	char line[320], path[ROM_PATH];
	int status = 0;
	while (f && fgets(line, sizeof(line), f)) {
		if (!strchr(line, '\n') && !feof(f)) {
			int ch;
			do ch = fgetc(f); while (ch != EOF && ch != '\n');
			status = -1;
			continue;
		}
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#') continue;
		char *title = strchr(line, '\t');
		if (!title) { status = -1; continue; }
		*title++ = 0;
		if (!pcfps_rel(line) || !*title || strlen(title) >= 192 || strchr(title, '\t')) {
			status = -1;
			continue;
		}
		struct stat st;
		if (snprintf(path, sizeof(path), "%s/%s", systems[PCFPS].root, line) >= (int)sizeof(path) ||
		    stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) {
			status = -1;
			continue;
		}
		for (size_t i=0; i<COUNT_OF(catalog); i++)
			if (!strcasecmp(line,catalog[i].path)) seen[i]=1;
		if (!visit(path, title)) { fclose(f); return -1; }
	}
	if (f) {
		if (ferror(f)) status = -1;
		fclose(f);
	}
	for (size_t i=0; i<COUNT_OF(catalog); i++) {
		if (seen[i]) continue;
		snprintf(path,sizeof(path),FPS_ROOT "%s",catalog[i].path);
		if (!present(path)) continue;
		int skip = 0;
		for (size_t j=0; j<COUNT_OF(expansions); j++)
			if (!strcmp(catalog[i].path,expansions[j][0]) && companion(path,expansions[j][1])) skip=1;
		if (!skip && !visit(path,catalog[i].title)) return -1;
	}
	return status;
}

static int read_meta_name(const char *dir_path, char *out, size_t out_size)
{
	char meta_path[ROM_PATH];
	if (snprintf(meta_path, sizeof(meta_path), "%s/meta.xml", dir_path) >= (int)sizeof(meta_path))
		return 0;
	FILE *f = fopen(meta_path, "rb");
	if (!f) return 0;
	char buf[4096];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	const char *open = NULL;
	for (const char *p = buf; *p; p++) {
		if (*p == '<' && !strncasecmp(p, "<name>", 6)) {
			open = p + 6;
			break;
		}
	}
	if (!open) return 0;
	const char *close = NULL;
	for (const char *p = open; *p; p++) {
		if (*p == '<' && !strncasecmp(p, "</name>", 7)) {
			close = p;
			break;
		}
	}
	if (!close) return 0;
	while (open < close && isspace((unsigned char)*open)) open++;
	while (close > open && isspace((unsigned char)close[-1])) close--;
	if (open >= close) return 0;
	size_t len = 0;
	int prev_space = 0;
	for (const char *p = open; p < close && len + 1 < out_size; ) {
		unsigned char c = (unsigned char)*p;
		if (c == '&') {
			if (!strncmp(p, "&amp;", 5)) { c = '&'; p += 5; }
			else if (!strncmp(p, "&lt;", 4)) { c = '<'; p += 4; }
			else if (!strncmp(p, "&gt;", 4)) { c = '>'; p += 4; }
			else if (!strncmp(p, "&quot;", 6)) { c = '"'; p += 6; }
			else if (!strncmp(p, "&apos;", 6)) { c = '\''; p += 6; }
			else { p++; }
		} else {
			p++;
		}
		if (isspace(c)) {
			if (!prev_space && len > 0) out[len++] = ' ';
			prev_space = 1;
			continue;
		}
		prev_space = 0;
		if ((c & 0xc0) == 0x80) continue;
		out[len++] = (c >= 32 && c < 127) ? (char)c : '?';
	}
	while (len > 0 && out[len - 1] == ' ') len--;
	out[len] = 0;
	return len > 0;
}

static int scan_homebrew(rom_visitor visit)
{
	int status = 0;
	for (size_t i = 0; i < HOMEBREW_KNOWN_COUNT; i++) {
		char dol_path[ROM_PATH];
		snprintf(dol_path, sizeof(dol_path), "%s/%s/boot.dol",
		         systems[HOMEBREW].root, homebrew_known[i].dir);
		if (present(dol_path) && !visit(dol_path, homebrew_known[i].title)) return -1;
	}
	DIR *d = opendir(systems[HOMEBREW].root);
	if (!d) return 0;
	struct dirent *de;
	for (;;) {
		errno = 0;
		de = readdir(d);
		if (!de) { if (errno) status = -1; break; }
		const char *name = de->d_name;
		if (!homebrew_dir_ok(name) || homebrew_excluded(name)) continue;
		int known = 0;
		for (size_t i = 0; i < HOMEBREW_KNOWN_COUNT; i++)
			if (!strcasecmp(name, homebrew_known[i].dir)) { known = 1; break; }
		if (known) continue;
		char dir_path[ROM_PATH], exec_path[ROM_PATH];
		if (snprintf(dir_path, sizeof(dir_path), "%s/%s", systems[HOMEBREW].root, name) >= (int)sizeof(dir_path))
			continue;
		struct stat st;
#ifdef _DIRENT_HAVE_D_STAT
		if (!S_ISDIR(de->d_stat.st_mode)) continue;
#else
		if (stat(dir_path, &st) || !S_ISDIR(st.st_mode)) continue;
#endif
		int found = 0;
		static const char *const bins[] = { "boot.dol", "boot.elf" };
		for (size_t b = 0; b < 2; b++) {
			if (snprintf(exec_path, sizeof(exec_path), "%s/%s", dir_path, bins[b]) >= (int)sizeof(exec_path))
				continue;
			if (!stat(exec_path, &st) && S_ISREG(st.st_mode) && st.st_size > 0) {
				found = 1;
				break;
			}
		}
		if (!found) continue;
		char title[192];
		if (!read_meta_name(dir_path, title, sizeof(title)))
			snprintf(title, sizeof(title), "%.191s", name);
		if (!visit(exec_path, title)) { status = -1; break; }
	}
	closedir(d);
	return status;
}

int scan_roms(enum core core, int folder, rom_visitor visit)
{
	if ((unsigned)core >= CORES || core == WIIWARE || (folder && !folder_name(core, folder))) return -1;
	const folder_t *f = folder ? &categories[core].items[folder-1] : NULL;
	if (core == ARCADE_TATE) return scan_arcade(core, NULL, visit);
	if (core == ARCADE) return f ? scan_arcade(core, f->dir, visit) : 0;
	if (core == PCFPS) return scan_pcfps(visit);
	if (core == HOMEBREW) return scan_homebrew(visit);
	const char *dir = f ? f->dir : core == GBC ? "Licensed" : NULL;
	char path[ROM_PATH];
	snprintf(path, sizeof(path), "%s%s%s", systems[core].root, dir ? "/" : "", dir ? dir : "");
	return walk(core, path, 0, visit);
}

static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

/* Never allow a section to overwrite the staged file, loader, argv or IOS. */
static int room(uint32_t addr, uint32_t n)
{
	return (addr >= 0x80000100 && addr < 0x81800000 && n <= 0x81800000-addr) ||
	       (addr >= 0x90000000 && addr < APP_BASE && n <= APP_BASE-addr);
}

int executable_type(const uint8_t *p, size_t size)
{
	if (size < 256 || size > LOADER_BASE-APP_BASE) return -1;
	int elf = !memcmp(p, "\177ELF", 4);
	uint32_t entry = be32(p + (elf ? 24 : 224));
	uint32_t count = 18, table = 0;
	if (elf) {
		if (p[4]!=1 || p[5]!=2 || be32(p+16)!=0x00020014 || (be32(p+40)&65535)!=32) return -1;
		table = be32(p+28);
		count = be32(p+44)>>16;
		if (!table || table%4 || table>size || count>(size-table)/32) return -1;
		entry = (entry & 0x3fffffff) | 0x80000000;
	} else if (be32(p+220) && !room(be32(p+216), be32(p+220))) return -1;
	if (entry%4) return -1;
	int type = -1;
	for (uint32_t i=0; i<count; ++i) {
		uint32_t off, addr, len, mem;
		if (elf) {
			const uint8_t *ph = p + table + i*32;
			if (be32(ph)!=1) continue;
			off=be32(ph+4); addr=(be32(ph+12)&0x3fffffff)|0x80000000;
			len=be32(ph+16); mem=be32(ph+20);
		} else {
			off=be32(p+i*4); addr=be32(p+72+i*4); len=mem=be32(p+144+i*4);
		}
		if (!mem && !len) continue;
		if (len>mem || off>size || len>size-off || !room(addr,mem)) return -1;
		if (entry>=addr && entry-addr<len) {
			uint32_t left = len-(entry-addr);
			if (left<4) return -1;
			type = left>=32 && !memcmp(p+off+(entry-addr)+4,"_arg",4);
		}
	}
	return type;
}
