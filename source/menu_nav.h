#ifndef MENU_NAV_H
#define MENU_NAV_H

enum { K_UP = 1, K_DOWN = 2, K_LEFT = 4, K_RIGHT = 8, K_A = 16, K_B = 32,
       K_TABL = 64, K_TABR = 128, K_HOME = 256, K_ZL = 512, K_ZR = 1024,
       K_SELECT = 32768, K_START = 65536 };
enum { RAIL_COUNT = 27, K_JUMP = K_ZL | K_ZR };

static inline int rail_bucket(unsigned char ch)
{
	if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
	return ch >= 'A' && ch <= 'Z' ? ch - 'A' + 1 : 0;
}

/* Store row + 1 so zero means absent, even when row zero is a game. */
typedef struct { int first[RAIL_COUNT]; } rail_t;

static inline void rail_add(rail_t *rail, int row, unsigned char ch)
{
	int b = rail_bucket(ch);
	if (!rail->first[b]) rail->first[b] = row + 1;
}

static inline int rail_jump(const rail_t *rail, int row, unsigned char ch, int keys)
{
	int dir = keys & K_JUMP;
	if (dir != K_ZL && dir != K_ZR) return row;
	if (keys & (K_SELECT | K_TABL | K_TABR | K_A | K_B | K_HOME)) return row;
	int b = rail_bucket(ch);
	for (int i = 1; i < RAIL_COUNT; i++) {
		b = (b + (dir == K_ZR ? 1 : RAIL_COUNT - 1)) % RAIL_COUNT;
		if (rail->first[b]) return rail->first[b] - 1;
	}
	return row;
}

/* Repeat more slowly than row scrolling. Ignore a chord until a fresh press. */
static inline int jump_event(int held, int prev, int *timer)
{
	int dir = held & K_JUMP;
	if (!dir || dir == K_JUMP) {
		*timer = 0;
		return 0;
	}
	if (dir & ~prev) {
		*timer = 24;
		return dir;
	}
	if (*timer && !--*timer) {
		*timer = 9;
		return dir;
	}
	return 0;
}

enum { T_GAMES, T_SYSTEM, T_COUNT };

static inline int menu_view(int view, int keys)
{
	if (keys & K_SELECT) return view == T_GAMES ? T_SYSTEM : T_GAMES;
	return keys & K_B ? T_GAMES : view;
}

static inline int menu_root_back_to_title(int view, int library, int folder, int keys)
{
	return view == T_GAMES && library < 0 && folder == 0 && (keys & K_B) && !(keys & K_SELECT);
}

static inline int menu_bgm_should_play(int on_title, int bgm_allowed, int sd_ok, int music_enabled)
{
	return !on_title && bgm_allowed && sd_ok && music_enabled;
}

/* On disk, 1 and 2 belonged to Channels and Apps. */
static inline int saved_view(int view) { return view == T_SYSTEM ? 3 : 0; }
static inline int restored_view(int id) { return id == 3 ? T_SYSTEM : id == 0 ? T_GAMES : -1; }

#endif
