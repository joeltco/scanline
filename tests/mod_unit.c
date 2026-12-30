#include "mod_patch.h"
#include "mod_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void write_file(const char *path, const void *data, size_t len)
{
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(data, 1, len, f) == len);
	assert(fclose(f) == 0);
}

static size_t bps_put_varint(uint8_t *out, uint64_t val)
{
	size_t n = 0;
	for (;;) {
		uint8_t x = (uint8_t)(val & 0x7fu);
		val >>= 7;
		if (val == 0) {
			out[n++] = (uint8_t)(x | 0x80u);
			return n;
		}
		out[n++] = x;
		val--;
	}
}

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint8_t *build_bps_target_read(const uint8_t *base, size_t base_len,
                                      const uint8_t *target, size_t target_len,
                                      size_t *out_len)
{
	uint8_t *buf = malloc(target_len + 64);
	assert(buf != NULL);
	size_t pos = 0;
	memcpy(buf + pos, "BPS1", 4); pos += 4;
	pos += bps_put_varint(buf + pos, base_len);
	pos += bps_put_varint(buf + pos, target_len);
	pos += bps_put_varint(buf + pos, 0);
	pos += bps_put_varint(buf + pos, ((uint64_t)(target_len - 1) << 2) | 1u);
	memcpy(buf + pos, target, target_len); pos += target_len;
	put_le32(buf + pos, mod_patch_crc32(base, base_len)); pos += 4;
	put_le32(buf + pos, mod_patch_crc32(target, target_len)); pos += 4;
	put_le32(buf + pos, mod_patch_crc32(buf, pos)); pos += 4;
	*out_len = pos;
	return buf;
}

int main(void)
{
	/* 1. Hack filename clutter filter */
	assert(rom_is_hack_filename("Super Mario Bros [hack].nes") == 1);
	assert(rom_is_hack_filename("Super Mario World (Hack).sfc") == 1);
	assert(rom_is_hack_filename("Sonic (Romhack v2).md") == 1);
	assert(rom_is_hack_filename("Contra [h1].nes") == 1);
	assert(rom_is_hack_filename("Contra [hM04].nes") == 1);
	assert(rom_is_hack_filename("Super Mario Bros. (World).nes") == 0);
	assert(rom_is_hack_filename("Hack n Slash (USA).nes") == 0);
	assert(rom_is_hack_filename("Mother (Japan) [T+Eng].nes") == 0);

	/* 2. All 20 cartridge systems mapped to sd:/patches/<system>/ */
	const enum core patchable[20] = {
		NES, FDS, SNES, GB, GBC, GBA, GENESIS, GAMEGEAR, SMS, NGP,
		NGPC, PCE, SGX, A2600, A5200, A7800, LYNX, WSC, MSX, MSX2
	};
	for (int i = 0; i < 20; i++) {
		char dir[ROM_PATH];
		assert(mod_patch_system_slug(patchable[i]) != NULL);
		assert(mod_patch_system_dir(patchable[i], dir, sizeof dir));
	}
	assert(mod_patch_system_slug(ARCADE) == NULL);
	assert(mod_patch_system_slug(ARCADE_TATE) == NULL);
	assert(mod_patch_system_slug(PSX) == NULL);
	assert(mod_patch_system_slug(PCFPS) == NULL);

	/* 3. IPS & >609 KB (up to 4 MB) BPS soft-patching in RAM */
	const uint8_t ips[] = {
		'P','A','T','C','H',
		0x00,0x00,0x02, 0x00,0x04, 'M','O','D','!',
		0x00,0x00,0x08, 0x00,0x00, 0x00,0x03, 0x77,
		'E','O','F'
	};
	uint8_t base_small[32];
	memset(base_small, 0x11, sizeof base_small);
	uint8_t *out = NULL;
	size_t out_len = 0;
	char sha_base[65], sha_pat[65], sha_out[65];
	assert(mod_patch_apply(base_small, sizeof base_small, ips, sizeof ips,
	                       &out, &out_len, sha_base, sha_pat, sha_out));
	assert(out_len == sizeof base_small);
	assert(memcmp(out + 2, "MOD!", 4) == 0);
	assert(out[8] == 0x77 && out[9] == 0x77 && out[10] == 0x77);
	assert(strcmp(sha_base, sha_out) != 0);
	free(out);

	/* Large >609 KB BPS patch (Star Ocean scale) */
	const size_t rom_sz = 640 * 1024;
	uint8_t *big_base = malloc(rom_sz);
	uint8_t *big_target = malloc(rom_sz);
	assert(big_base && big_target);
	for (size_t i = 0; i < rom_sz; i++) {
		big_base[i] = (uint8_t)((i * 31u + 17u) & 0xffu);
		big_target[i] = (uint8_t)(big_base[i] ^ 0xa5u);
	}
	size_t bps_len = 0;
	uint8_t *bps = build_bps_target_read(big_base, rom_sz, big_target, rom_sz, &bps_len);
	assert(bps_len > 609660u && bps_len <= MOD_PATCH_MAX_SIZE);
	assert(mod_patch_apply(big_base, rom_sz, bps, bps_len, &out, &out_len, NULL, NULL, NULL));
	assert(out_len == rom_sz && memcmp(out, big_target, rom_sz) == 0);
	free(out);

	/* 4. SD layout, discovery, per-game matching, and offline modcache launch */
	assert(setup_defaults());
	const char *gbc_rom = "sd:/vbagx/roms/GBC/Licensed/Star Ocean - Blue Sphere (Japan).gbc";
	const char *gbc_clean = "sd:/vbagx/roms/GBC/Licensed/Tetris (World).gbc";
	const char *gbc_patch = "sd:/patches/gbc/Star Ocean - Blue Sphere [English].bps";
	const char *nes_rom = "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes";
	write_file(gbc_rom, big_base, rom_sz);
	write_file(gbc_clean, base_small, sizeof base_small);
	write_file(gbc_patch, bps, bps_len);
	write_file(nes_rom, base_small, sizeof base_small);

	/* Modded GBC game -> A opens popup with ONLY PLAY / MODS (1) / BACK (ZERO PLAY ONLINE!) */
	game_popup_t gp;
	game_popup_init(&gp, GBC, "Star Ocean - Blue Sphere", gbc_rom, "gbc  Game Boy Color", true);
	assert(gp.has_mods && gp.matched_count == 1);
	assert(game_popup_should_open_on_a(&gp) == true);
	assert(gp.action_count == 3);
	assert(gp.actions[0] == GAME_ACT_PLAY);
	assert(gp.actions[1] == GAME_ACT_MODS);
	assert(gp.actions[2] == GAME_ACT_BACK);

	/* Horizontal 320x240 safe-area render check (x:16..304, y:16..224) */
	uint32_t *fb = calloc(MOD_W * MOD_H, sizeof(uint32_t));
	assert(fb != NULL);
	mod_canvas_t cv;
	mod_canvas_init(&cv, fb, true);
	game_popup_draw(&gp, &cv, true);
	assert(cv.min_x >= MOD_SAFE_X0 && cv.max_x <= MOD_SAFE_X1);
	assert(cv.min_y >= MOD_SAFE_Y0 && cv.max_y <= MOD_SAFE_Y1);

	/* Navigate to MODS (1) -> draw Mods Picker -> select patch -> PLAY_MOD */
	game_popup_handle_input(&gp, MP_DOWN);
	game_popup_handle_input(&gp, MP_A);
	assert(gp.view == GAME_POPUP_VIEW_MODS);
	mod_canvas_init(&cv, fb, true);
	game_popup_draw(&gp, &cv, true);
	assert(cv.min_x >= MOD_SAFE_X0 && cv.max_x <= MOD_SAFE_X1);
	assert(cv.min_y >= MOD_SAFE_Y0 && cv.max_y <= MOD_SAFE_Y1);

	game_popup_handle_input(&gp, MP_A);
	assert(gp.result == GAME_POPUP_RES_PLAY_MOD);
	assert(strcmp(gp.chosen_patch_path, gbc_patch) == 0);
	assert(strcmp(gp.chosen_mod_label, "English") == 0);

	/* Prepare offline modcache launch and verify original ROM stays untouched */
	command_t cmd;
	char cached[ROM_PATH], err[64];
	assert(mod_patch_prepare_offline_launch(GBC, gbc_rom, gp.chosen_patch_path,
	                                        gp.game_title, gp.chosen_mod_label,
	                                        &cmd, cached, NULL, NULL, NULL, err));
	assert(strstr(cached, "sd:/menu240/modcache/gbc/") == cached);
	FILE *cf = fopen(cached, "rb");
	assert(cf != NULL);
	uint8_t *got = malloc(rom_sz);
	assert(got != NULL && fread(got, 1, rom_sz, cf) == rom_sz);
	fclose(cf);
	assert(memcmp(got, big_target, rom_sz) == 0);
	free(got);
	/* Verify base ROM untouched */
	FILE *bf = fopen(gbc_rom, "rb");
	assert(bf != NULL);
	uint8_t *orig = malloc(rom_sz);
	assert(orig != NULL && fread(orig, 1, rom_sz, bf) == rom_sz);
	fclose(bf);
	assert(memcmp(orig, big_base, rom_sz) == 0);
	free(orig);
	game_popup_free(&gp);

	/* Unmodded GBC AND unmodded NES -> A launches directly (NO popup, NO Online!) */
	assert(game_popup_should_open_on_a_for_rom(GBC, "Tetris", gbc_clean, true) == false);
	assert(game_popup_should_open_on_a_for_rom(NES, "Super Mario Bros.", nes_rom, true) == false);

	/* TATE 90-degree rotated popup safe-area render check */
	game_popup_init(&gp, ARCADE_TATE, "DoDonPachi", "sd:/roms/arcade/TATE/classic/ddonpach.zip", "TATE", true);
	assert(!gp.has_mods && gp.action_count == 2);
	assert(gp.actions[0] == GAME_ACT_PLAY && gp.actions[1] == GAME_ACT_BACK);
	assert(game_popup_should_open_on_a(&gp) == false);
	mod_canvas_init(&cv, fb, true);
	cv.rot90 = true;
	game_popup_draw(&gp, &cv, true);
	assert(cv.min_x >= MOD_SAFE_X0 && cv.max_x <= MOD_SAFE_X1);
	assert(cv.min_y >= MOD_SAFE_Y0 && cv.max_y <= MOD_SAFE_Y1);
	game_popup_free(&gp);

	free(fb);
	free(bps);
	free(big_base);
	free(big_target);
	puts("Offline Mod Patcher, 4MB BPS/IPS, Game Action Popup (zero Online) and 16px CRT bounds passed");
	return 0;
}
