#ifndef MENU240_RELOAD_H
#define MENU240_RELOAD_H
#include "launch.h"
#include <string.h>

/* Match the Arena2Hi initialization in the installed libogc revisions.
 * Never modify IPC bounds (also 0x933e0000) or a file on disk. Only
 * accept a unique instruction sequence in a validated DOL text section. */
static inline int prepare_reload(uint8_t *dol, int retroarch)
{
	static const uint8_t old[] = {
		0x3d,0x00,0x93,0x3e, 0x7f,0xea,0xfb,0x78,
		0x39,0x08,0,0, 0x91,0x0d
	};
	static const uint8_t station[] = {
		0x3d,0x20,0x93,0x3e, 0x39,0x29,0,0, 0x91,0x2d
	};
	static const uint8_t modern[] = {
		0x3d,0x20,0x80,0, 0x61,0x29,0x31,0, 0x81,0x29,0,0x28,
		0x2c,0x09,0,0, 0x40,0x82,0xfc,0xb8, 0x3d,0x20,0x93,0x3e,
		0x39,0x29,0,0, 0x4b,0xff,0xfc,0xac
	};
	/* The config writer requests setvbuf(file,NULL,_IOFBF,16384).
	 * When MEM1 is full, wrapped malloc returns MEM2 but fclose uses
	 * newlib _free_r directly. Use _IONBF for this one stream. The
	 * existing config dump buffer, close and rename still run. */
	static const uint8_t args[] = {
		0x38,0xc0,0x40,0, 0x38,0xa0,0,0, 0x38,0x80,0,0
	};
	static const uint8_t legacy_dump[] = {
		0x7f,0xa5,0xeb,0x78, 0x7f,0x64,0xdb,0x78, 0x7f,0xc3,0xf3,0x78
	};
	static const uint8_t modern_dump[] = {
		0x7f,0x85,0xe3,0x78, 0x7f,0xa4,0xeb,0x78, 0x7f,0xc3,0xf3,0x78
	};
	uint8_t *site = NULL, *writer = NULL;
	int reg = 0;
	for (int i=0; i<7; i++) {
		uint32_t off, len;
		memcpy(&off, dol + i*4, 4);
		memcpy(&len, dol + 144 + i*4, 4);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
		off = __builtin_bswap32(off);
		len = __builtin_bswap32(len);
#endif
		if (!len) continue;
		for (uint32_t j=0; j+32<=len; j+=4) {
			uint8_t *p = dol + off + j;
			if (retroarch && *p == 0x38 && !memcmp(p, args, sizeof args)
			    && p[12] == 0x48 && (p[15] & 3) == 1 && p[28] == 0x4b
			    && (p[31] & 3) == 1 &&
			    (!memcmp(p+16, legacy_dump, sizeof legacy_dump) ||
			     !memcmp(p+16, modern_dump, sizeof modern_dump))) {
				if (writer) return 0;
				writer = p;
			}
			if (*p != 0x3d) continue;
			int r;
			if (!memcmp(p, old, sizeof old)) r = 0;
			else if (!memcmp(p, station, sizeof station)) r = 0x20;
			else if (!memcmp(p, modern, sizeof modern)) {
				/* Replace lwz r9,0x28(r9) with lis r9,RETURN_BASE@h. */
				p += 8;
				r = 0x20;
			} else continue;
			if (site) return 0;
			site = p;
			reg = r;
		}
	}
	if (!site || (retroarch && !writer)) return 0;
	if (writer) {
		writer[2] = 0; /* li r6,0 */
		writer[7] = 2; /* li r5,_IONBF */
	}
	site[0] = 0x3d;
	site[1] = reg;
	site[2] = RETURN_BASE >> 24;
	site[3] = (RETURN_BASE >> 16) & 255;
	return 1;
}
#endif
