#include "art.h"
#include <stdio.h>
#include <string.h>

static const char *const names[CORES] = {
	[NES]="nes", [SNES]="snes", [GB]="gb", [GENESIS]="genesis", [PSX]="psx",
	[ARCADE]="arcade", [GAMEGEAR]="gamegear", [NGP]="ngp", [PCE]="pce",
	[SGX]="sgx", [SMS]="sms", [A2600]="a2600", [A7800]="a7800", [LYNX]="lynx",
	[WSC]="wsc", [MSX]="msx", [MSX2]="msx2", [A5200]="a5200", [WIIWARE]="wiiware",
	[FDS]="fds", [GBC]="gbc", [GBA]="gba", [SEGACD]="segacd", [NGPC]="ngpc",
	[PCFPS]="pcfps", [ARCADE_TATE]="arcade-tate", [HOMEBREW]="homebrew"
};

/* M24T v1: big endian, 16-byte header and 16-byte sorted entries. */
typedef struct { uint64_t hash; uint32_t offset[2]; } record_t;

_Static_assert(sizeof(record_t)==16 && sizeof(image_t)==9136, "M24T layout");
enum { MAX_GAMES=1024, SETTLE=6 };
static record_t records[MAX_GAMES];
static image_t pair[2];
static FILE *pack;
static int active=-1, count, pending;
static uint64_t selected;
static bool visible, present[2];

static uint32_t be32(uint32_t v)
{
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	return __builtin_bswap32(v);
#else
	return v;
#endif
}

static uint64_t game_hash(const char *name)
{
	uint64_t h = UINT64_C(14695981039346656037);
	while (*name) {
		unsigned char c = *name++;
		if (c >= 'A' && c <= 'Z') c += 'a'-'A';
		h = (h ^ c) * UINT64_C(1099511628211);
	}
	return h;
}

void thumbs_close(void)
{
	if (pack) fclose(pack);
	pack = NULL;
	active = -1;
	count = pending = 0;
	present[0] = present[1] = visible = false;
}

static void open_pack(int core)
{
	char path[64];
	const uint8_t prefix[12] = {'M','2','4','T', 0,1, 0,THUMB_W, 0,THUMB_H, 0,0};
	uint32_t hdr[4];
	active = core;
	snprintf(path, sizeof(path), "sd:/menu240/thumbs/%s.pak", names[core]);
	pack = fopen(path, "rb");
	if (!pack) return;
	if (fread(hdr, sizeof(hdr), 1, pack) != 1 ||
	    memcmp(hdr, prefix, sizeof(prefix)) ||
	    be32(hdr[3]) > MAX_GAMES) goto invalid;
	count = be32(hdr[3]);
	if (fread(records, sizeof(record_t), count, pack) != (size_t)count) goto invalid;
	uint32_t end = 16 + count*16;
	for (int i=0; i<count; i++) {
		record_t *r = &records[i];
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
		r->hash = __builtin_bswap64(r->hash);
#endif
		if (i && r->hash <= records[i-1].hash) goto invalid;
		for (int j=0; j<2; j++) {
			uint32_t off = r->offset[j] = be32(r->offset[j]);
			if (!off) continue;
			if (off != end) goto invalid;
			end += sizeof(image_t);
		}
	}
	return;
invalid:
	fclose(pack);
	pack = NULL;
	count = 0;
}

static void load_pair(void)
{
	int lo=0, hi=count;
	while (lo < hi) {
		int mid = (lo+hi)/2;
		if (records[mid].hash < selected) lo = mid+1;
		else hi = mid;
	}
	if (lo == count || records[lo].hash != selected) return;
	const uint32_t *off = records[lo].offset;
	int first = off[0] ? 0 : 1;
	int n = !!off[0] + !!off[1];
	if (!n || fseek(pack, off[first], SEEK_SET) ||
	    fread(pair+first, sizeof(image_t), n, pack) != (size_t)n) return;
	for (int j=first; j<first+n; j++) {
		for (int i=0; i<256; i++)
			pair[j].palette[i] = be32(pair[j].palette[i]);
		present[j] = true;
	}
}

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
#include "art_match.h"
#endif

void thumbs_update(int core, const char *title, bool moving)
{
    thumbs_game(core,title,NULL,moving);
}

void thumbs_game(int core, const char *title, const char *path, bool moving)
{
	if (core != active && active != -1) thumbs_close();
	if (!title || (unsigned)core >= CORES) {
		present[0] = present[1] = visible = false;
		return;
	}
	uint64_t hash = game_hash(title);
	static uint64_t last_path;
    uint64_t id = path ? game_hash(path) : 0;
    if (!visible || hash != selected || id != last_path) {
        last_path = id;
		pending = visible || moving ? SETTLE : 0;
		present[0] = present[1] = false;
		selected = hash;
		visible = true;
	} else if (pending < 0) return;
	else if (moving) pending = SETTLE;
	else if (pending) pending--;
	if (!pending) {
		if (active != core) open_pack(core);
		load_pair();
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
        if (!present[0] || !present[1]) {
            match_t m=art_match(core,path);
            for (int i=0;i<2;i++)
                if (!present[i] && (m.mask>>i & 1)) present[i]=cache_read(m.key,i,&pair[i]);
        }
#endif
        pending = -1;
	}
}

bool thumbs_loading(void)
{
	return visible && pending > 0;
}

bool thumbs_blit(unsigned slot, uint32_t *dst, unsigned stride)
{
	if (slot >= 2 || !present[slot]) return false;
	const image_t *img = &pair[slot];
	const uint8_t *src = img->pixels;
	for (int y=0; y<THUMB_H; y++, dst+=stride)
		for (int x=0; x<THUMB_W; x++)
			dst[x] = img->palette[*src++];
	return true;
}

bool thumbs_blit_tate(unsigned slot, uint32_t *fb, int u0, int v0)
{
	if (slot >= 2 || !present[slot]) return false;
	const image_t *img = &pair[slot];
	const int crop = (THUMB_W - TATE_THUMB_W) / 2;
	for (int ty=0; ty<THUMB_H; ty++) {
		int x = v0 + ty;
		if ((unsigned)x >= 320u) continue;
		const uint8_t *src = img->pixels + ty * THUMB_W + crop;
		for (int tx=0; tx<TATE_THUMB_W; tx++) {
			int y = 239 - (u0 + tx);
			uint32_t c = img->palette[src[tx]];
			if ((unsigned)y < 240u) fb[y*320 + x] = c;
		}
	}
	return true;
}
