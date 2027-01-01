#include "../source/launch.h"
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <sys/stat.h>

#define ROOT "sd:/roms/pcfps/"
static int count;
static void put(const char *name,const char *value)
{
	FILE *f=fopen(name,"wb");
	assert(f && fputs(value,f)>=0 && !fclose(f));
}
static int check(const char *path,const char *title)
{
	command_t cmd={0};
	assert(*title && game_command(&cmd,PCFPS,path) && cmd.count==3);
	const char *dir=cmd.bytes+strlen(cmd.bytes)+1;
	assert(strlen(dir)==strrchr(path,'/')-path && !strncmp(dir,path,strlen(dir)));
	assert(!strcmp(dir+strlen(dir)+1,strrchr(path,'/')+1));
	count++;
	return 1;
}
static int arcade_check(const char *path,const char *title)
{
	command_t cmd={0};
	assert(!strcmp(title,"game") && game_command(&cmd,ARCADE,path));
	assert(strstr(cmd.bytes,"mame2003_plus"));
	count++;
	return 1;
}
int main(void)
{
	assert(setup_defaults());
	struct stat st;
	const char *removed_dirs[] = {
		"sd:/fceugx/roms/NES/Translations",
		"sd:/fceugx/roms/FDS/Translations",
		"sd:/vbagx/roms/GBC/Translations",
		"sd:/menu240/exact/fceugx/roms/NES/Translations",
		"sd:/menu240/exact/fceugx/roms/FDS/Translations",
		"sd:/menu240/exact/vbagx/roms/GBC/Translations",
	};
	for (size_t i=0; i<sizeof(removed_dirs)/sizeof(*removed_dirs); i++)
		assert(stat(removed_dirs[i], &st) != 0);
	const char *patch_dirs[] = {
		"sd:/patches/nes", "sd:/patches/fds", "sd:/patches/snes",
		"sd:/patches/gb", "sd:/patches/gbc", "sd:/patches/gba",
		"sd:/patches/genesis", "sd:/patches/sms", "sd:/patches/gamegear",
		"sd:/patches/pce", "sd:/patches/sgx", "sd:/patches/ngp",
		"sd:/patches/ngpc", "sd:/patches/wsc", "sd:/patches/a2600",
		"sd:/patches/a5200", "sd:/patches/a7800", "sd:/patches/lynx",
		"sd:/patches/msx", "sd:/patches/msx2",
	};
	for (size_t i=0; i<sizeof(patch_dirs)/sizeof(*patch_dirs); i++)
		assert(!stat(patch_dirs[i], &st) && S_ISDIR(st.st_mode));
	assert(!folder_name(NES, 1) && !folder_name(FDS, 1) && !folder_name(GBC, 1));
	assert(folder_name(ARCADE, 1) != NULL);
	assert(scan_roms(NES, 1, check) == -1 && scan_roms(FDS, 1, check) == -1 && scan_roms(GBC, 1, check) == -1);
	int mc = NES, mf = 1;
	migrate_game(&mc, &mf, "sd:/fceugx/roms/NES/Translations/Legacy.nes");
	assert(mc == NES && mf == 0);
	mc = FDS; mf = 1;
	migrate_game(&mc, &mf, "sd:/fceugx/roms/FDS/Translations/Legacy.fds");
	assert(mc == FDS && mf == 0);
	mc = GBC; mf = 1;
	migrate_game(&mc, &mf, "sd:/vbagx/roms/GBC/Translations/Legacy.gbc");
	assert(mc == GBC && mf == 0);
	assert(!scan_roms(PCFPS,0,check) && count==0);
	/* Auto-detection can request MSX2+ firmware absent from both profiles. */
	for (int i=0; i<2; i++) {
		const char *opt = i ? "sd:/menu240/msx2/config/blueMSX/blueMSX.opt"
		                    : "sd:/menu240/msx/config/blueMSX/blueMSX.opt";
		char line[80];
		FILE *profile = fopen(opt, "rb");
		assert(profile && fgets(line, sizeof line, profile));
		assert(!strcmp(line, i ? "bluemsx_msxtype = \"MSX2\"\n" : "bluemsx_msxtype = \"MSX\"\n"));
		assert(fgets(line, sizeof line, profile) && !strcmp(line, "bluemsx_vdp_synctype = \"60Hz\"\n"));
		fclose(profile);
		put(opt, "player settings");
		assert(setup_defaults());
		profile = fopen(opt, "rb");
		assert(profile && fgets(line, sizeof line, profile) && !strcmp(line, "player settings"));
		fclose(profile);
	}
	put("sd:/menu240/pcfps/options.cfg","personal");
	put("sd:/menu240/pcfps/saves/test","saved");
	put("sd:/menu240/pcfps-titles.tsv","blood/BLOOD.INI\tMy Blood\n");
	assert(setup_defaults());
	for (int i=0; i<2; i++) {
		FILE *f=fopen(i?"sd:/menu240/pcfps/options.cfg":"sd:/menu240/pcfps/saves/test","rb");
		char buf[24];
		assert(f && fgets(buf,sizeof buf,f) && !strcmp(buf,i?"personal":"saved"));
		fclose(f);
	}
	assert(!strcmp(fps_missing(ROOT "blood/BLOOD.INI"),"MISSING BLOOD.RFF"));
	{
		const char *bf[]={"BLOOD.RFF","SOUNDS.RFF","GUI.RFF","SURFACE.DAT","VOXEL.DAT"};
		for (size_t i=0;i<5;i++) { char p[128]; snprintf(p,sizeof p,ROOT "blood/%s",bf[i]); put(p,"x"); }
		for (int i=0;i<=17;i++) { char p[128]; snprintf(p,sizeof p,ROOT "blood/TILES%03d.ART",i); put(p,"x"); }
		/* NBlood clean-room host does NOT require nblood.pk3. */
		assert(!strcmp(fps_missing(ROOT "blood/BLOOD.INI"),"MISSING nblood_libretro_wii.dol"));
	}
	assert(!strcmp(fps_missing(ROOT "wolf3d/wl6/vswap.wl6"),"MISSING audiohed.wl6"));
	assert(!strcmp(fps_missing(ROOT "prboom/Nerve.m3u"),"MISSING nerve.wad"));
	assert(!strcmp(fps_missing(ROOT "sw/SW.GRP"),"MISSING voidsw_libretro_wii.dol"));
	FILE *f=fopen("catalog.tsv","r");
	assert(f);
	char line[256],path[ROM_PATH];
	while (fgets(line,sizeof line,f)) {
		line[strcspn(line,"\t")]=0;
		snprintf(path,sizeof path,ROOT "%s",line);
		if (!strstr(path,".m3u")) put(path,"fixture");
	}
	fclose(f);
	put(ROOT "prboom/sigil.wad","x");
	put(ROOT "prboom/nerve.wad","x");
	put(ROOT "prboom/HEXDD.WAD","x");
	assert(!scan_roms(PCFPS,0,check) && count==20);
	count=0;
	put("sd:/roms/arcade/mame/game.zip","x");
	put("sd:/roms/arcade/neogeo/neogeo.zip","x");
	assert(!scan_roms(ARCADE,1,arcade_check) && count==1);
	put("sd:/menu240/arcade-titles.tsv","# curated\n");
	assert(!scan_roms(ARCADE,1,arcade_check) && count==1);

	/* Verify auto-migration of v2.3.x arcade CRT configs without wiping custom user settings. */
	{
		char buf[4096];
		size_t n;
		const char *old_horiz =
			"video_fullscreen_y = \"240\"\n"
			"video_smooth = \"false\"\n"
			"aspect_ratio_index = \"0\"\n"
			"input_menu_toggle_gamepad_combo = \"2\"\n"
			"rgui_menu_theme_preset = \"sd:/menu240/scanline240.cfg\"\n"
			"video_vfilter = \"false\"\n"
			"input_overlay_enable = \"false\"\n";
		const char *old_tate =
			"video_fullscreen_y = \"240\"\n"
			"video_smooth = \"false\"\n"
			"aspect_ratio_index = \"23\"\n"
			"rgui_menu_theme_preset = \"sd:/menu240/scanline240.cfg\"\n"
			"video_rotation = \"3\"\n"
			"video_vfilter = \"false\"\n"
			"custom_viewport_width = \"640\"\n"
			"custom_viewport_height = \"224\"\n"
			"custom_viewport_x = \"0\"\n"
			"custom_viewport_y = \"0\"\n"
			"input_overlay_enable = \"false\"\n";
		put("sd:/apps/retroarch-arcade/retroarch.cfg", old_horiz);
		put("sd:/apps/retroarch-arcade-tate/retroarch.cfg", old_tate);
		assert(setup_defaults());

		f = fopen("sd:/apps/retroarch-arcade/retroarch.cfg", "rb");
		assert(f); n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[n] = 0;
		assert(strstr(buf, "aspect_ratio_index = \"23\""));
		assert(strstr(buf, "custom_viewport_width = \"640\""));
		assert(strstr(buf, "custom_viewport_height = \"224\""));
		assert(strstr(buf, "custom_viewport_x = \"0\""));
		assert(strstr(buf, "custom_viewport_y = \"8\""));
		assert(strstr(buf, "input_menu_toggle_gamepad_combo = \"2\""));
		assert(!strstr(buf, "aspect_ratio_index = \"0\""));

		f = fopen("sd:/apps/retroarch-arcade-tate/retroarch.cfg", "rb");
		assert(f); n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[n] = 0;
		assert(strstr(buf, "custom_viewport_y = \"8\""));
		assert(!strstr(buf, "custom_viewport_y = \"0\""));
		assert(strstr(buf, "video_rotation = \"3\""));

		/* Custom user viewport settings must remain completely untouched. */
		const char *custom_vp =
			"video_fullscreen_y = \"240\"\n"
			"aspect_ratio_index = \"23\"\n"
			"rgui_menu_theme_preset = \"sd:/menu240/scanline240.cfg\"\n"
			"custom_viewport_width = \"640\"\n"
			"custom_viewport_height = \"224\"\n"
			"custom_viewport_x = \"0\"\n"
			"custom_viewport_y = \"12\"\n";
		put("sd:/apps/retroarch-arcade-tate/retroarch.cfg", custom_vp);
		assert(setup_defaults());
		f = fopen("sd:/apps/retroarch-arcade-tate/retroarch.cfg", "rb");
		assert(f); n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[n] = 0;
		assert(!strcmp(buf, custom_vp));
	}
	puts("20 FPS titles, arguments, missing files, preferences, arcade 224-in-240 migration and save preservation passed");
}
