/* !!! HARD RULE — 240p CRT ONLY — READ RULES_240P_CRT.md FIRST !!!
 * NEVER disable true 240p, deflicker-off, GCT video patches, IOS251/fakemote
 * Xbox USB input or the Scanline in-game pause overlay. Fix the conflict.
 */
#ifndef MENU240_WIIWARE_H
#define MENU240_WIIWARE_H
#include <stdint.h>
#include <string.h>

#define GECKO_DOL "sd:/apps/menu240/gecko-boot.dol"
typedef struct { uint64_t tid; char id[5]; const char *name; } channel_t;
static const channel_t wiiware[] = {
	{0x0001000157523945ULL, "WR9E", "Mega Man 9"},
	{0x0001000157525845ULL, "WRXE", "Mega Man 10"},
	{0x0001000157463445ULL, "WF4E", "Final Fantasy IV: The After Years"},
};
#define WARE_COUNT (sizeof(wiiware)/sizeof(wiiware[0]))

/* Select the Mega Man launch caption only. All three titles use the same hooks. */
static inline int wiiware_is_mega_man(uint64_t tid)
{
	return tid == 0x0001000157523945ULL || tid == 0x0001000157525845ULL;
}

static inline const channel_t *channel_by_tid(uint64_t tid)
{
	for (unsigned i=0; i<WARE_COUNT; i++)
		if (tid == wiiware[i].tid) return &wiiware[i];
	return NULL;
}
#endif
