#include "../source/art.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static uint32_t fb[320*240], portrait[320*240];

int main(void) {
    detect_fce_folders();
    assert(!art_match(NES,"unknown_private.nes").mask);
    assert(!art_match(ARCADE,"galagax.zip").mask);
    assert(!art_match(NES,"Super Mario Bros. (Unknown).nes").mask);
    assert(art_match(ARCADE,"GALAGA.zip").mask==3);
    assert(art_match(ARCADE,"galaga.zip").key==art_match(ARCADE_TATE,"GALAGA.zip").key);
    assert(art_match(NES,"Super Mario Bros. (World).nes").mask==3);
    int saved=0;
    for (int attempt=0;attempt<3 && saved<4;attempt++) {
        if (attempt) sleep(4);
        art=(art_job){0};
        art_run(NULL);
        printf("%s checked=%d saved=%d requests=%d missed=%d\n",art.result,art.checked,art.saved,art.requests,art.missed);
        assert(art.checked==4 && art.requests==4-saved);
        assert(art.missed==1+art.requests-art.saved);
        saved+=art.saved;
    }
    if(saved<4) {
        fprintf(stderr,"Fixture missing on CDN, only %d of 4 slots available\n",saved);
        return 1;
    }
    art=(art_job){0};
    art_run(NULL);
    assert(art.requests==0 && art.checked==4);
    for(int core=NES;core<=ARCADE_TATE;core+=ARCADE_TATE) {
        thumbs_game(core,core?"galaga":"Super Mario Bros.",core?"galaga.zip":"Super Mario Bros. (World).nes",false);
        for(int i=0;i<2;i++) {
            assert(thumbs_blit(i,fb+41*320+199,320));
            int u=i?127:17;
            assert(thumbs_blit_tate(i,portrait,u,56));
            for(int y=0;y<78;y++)for(int x=0;x<96;x++)
                assert(portrait[(239-u-x)*320+56+y]==fb[(41+y)*320+203+x]);
        }
        thumbs_close();
    }
    puts("horizontal, TATE, dedup and zero request repeat passed");
}
