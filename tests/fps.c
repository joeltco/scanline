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
	assert(!scan_roms(PCFPS,0,check) && count==0);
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
	puts("20 FPS titles, arguments, missing files, preferences and save preservation passed");
}
