#include "../source/video_codes.h"
#include "../source/launch.h"
#include <assert.h>

int main(void)
{
	assert(video_code(0));
	command_t bad = {0};
	assert(!wiiware_command(&bad,0));
	for (unsigned i=0; i<WARE_COUNT; ++i) {
		const channel_t *game = &wiiware[i];
		command_t c = {0};
		assert(wiiware_command(&c,game->tid));
		assert(c.count==2 && !strcmp(c.bytes,GECKO_DOL));
		assert(!strcmp(c.bytes+sizeof GECKO_DOL,game->id));
		char path[48];
		snprintf(path,sizeof path,"sd:/codes/%s.gct",game->id);
		assert(!video_code(game->tid));
		assert(!video_code(game->tid));
		unsigned char original[161], changed[161];
		FILE *f=fopen(path,"rb");
		assert(f);
		size_t n=fread(original,1,sizeof original,f);
		fclose(f);
		assert(n==(i==2?104:144));
		for (unsigned j=0;j<5;j++) {
			memcpy(changed,original,n);
			size_t len=n;
			if (j==0) changed[n/2]^=1;
			if (j==1) len--;
			if (j==2) changed[len++]=0;
			if (j==3) len=0;
			if (j==4) {
				memcpy(changed,i==0?WRXE:WR9E,sizeof WR9E);
				len=sizeof WR9E;
			}
			f=fopen(path,"wb");
			assert(f && fwrite(changed,1,len,f)==len && !fclose(f));
			assert(video_code(game->tid));
			unsigned char readback[162];
			f=fopen(path,"rb");
			assert(f && fread(readback,1,sizeof readback,f)==len && !fclose(f));
			assert(!memcmp(changed,readback,len));
		}
		assert(!remove(path) && !video_code(game->tid));
		printf("%s selection, restore and five conflicts passed\n",game->id);
	}
}
