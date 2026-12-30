#include "../source/art.h"
#include <assert.h>
#include <png.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/stat.h>

static int mode, calls;
int __wrap_statvfs(const char *path,struct statvfs *st) {
    st->f_bavail=mode==1?0:4096;
    st->f_frsize=4096;
    return 0;
}
void art_disconnect(void) {}
int art_fetch(const char *url,void *data,size_t cap) {
    calls++;
    assert(strstr(url,"/Named_Snaps/Super%20Mario%20Bros.%20%28World%29.png"));
    if(mode==2)return 0;
    if(mode==3){art.stop=1;return 0;}
    if(mode==4)return -1;
    png_image img={.version=PNG_IMAGE_VERSION,.width=2,.height=2,.format=PNG_FORMAT_RGB};
    unsigned char bytes[12]={255,0,0,0,255,0,0,0,255,255,255,255};
    assert(png_image_write_to_memory(&img,data,&cap,0,bytes,0,NULL));
    return cap;
}
static void run(int test,int expected) {
    mode=test;calls=0;
    art=(art_job){0};
    art_run(NULL);
    assert(calls==expected && art.requests==expected && art.checked>=1);
    printf("%s (%d saved)\n",art.result,art.saved);
}
int main(void) {
    assert(setup_defaults());
    const char *name="Super Mario Bros.";
    const char *path="sd:/fceugx/roms/NES/Super Mario Bros. (World).nes";
    FILE *f=fopen(path,"wb");assert(f);fputs("fixture",f);fclose(f);
    // A hand-packed custom title without a snap must always win.
    unsigned char hdr[32]={'M','2','4','T',0,1,0,104,0,78,[15]=1,[27]=32};
    uint64_t hash=UINT64_C(14695981039346656037);
    for(const char *s="super mario bros.";*s;s++)hash=(hash^*s)*UINT64_C(1099511628211);
    for(int i=0;i<8;i++)hdr[23-i]=hash>>(8*i);
    f=fopen("sd:/menu240/thumbs/nes.pak","wb");assert(f);
    fwrite(hdr,32,1,f);for(int i=0;i<9136;i++)fputc(42,f);fclose(f);
    run(1,0);assert(strstr(art.result,"SPACE"));
    run(2,1);assert(strstr(art.result,"NETWORK"));
    run(3,1);assert(strstr(art.result,"STOPPED"));
    run(4,1);assert(art.missed==1);
    char cache[104];art_path(cache,art_match(NES,path).key,1);
    strcat(cache,".part");f=fopen(cache,"wb");assert(f);fputs("truncated",f);fclose(f);
    run(5,1);assert(art.saved==1);
    run(6,0);
    uint32_t fb[104*78];
    thumbs_game(NES,name,path,false);
    assert(thumbs_blit(0,fb,104)&&fb[0]==0x2a2a2a2a);
    assert(thumbs_blit(1,fb,104)&&fb[0]!=0x2a2a2a2a);
    puts("Custom pack, low space, offline, cancellation, no match and retry passed");
}
