#include "update.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
static unsigned char buf[MAX_DOL];
static int fault;
static int local(const char *path,void *dest,size_t n){
 int meta=!strcmp(path,"latest/download/scanline.sig");
 assert(meta||!strcmp(path,"download/v2.3.13/scanline.dol"));
 FILE *f=fopen(meta?"new.sig":"new.dol","rb");assert(f);
 assert(fread(dest,1,n,f)==n);fclose(f);
 if(fault==(meta?1:2))((unsigned char*)dest)[32]^=1;
 return meta||fault!=3;
}
int main(void){
 size_t n;Release r;
 assert(select_image(buf,&n)==0);
 fault=1;assert(check_release(&r,local)==-1);
 fault=0;assert(check_release(&r,local)==1);
 assert(install_release(&r,local,buf,0));
 for(fault=2;fault<=3;fault++){
 assert(install_release(&r,local,buf,MAX_DOL));assert(select_image(buf,&n)==0);
 }
 fault=0;
 assert(!install_release(&r,local,buf,MAX_DOL));
 assert(staged_image(&r,buf));
 assert(install_release(&r,local,buf,MAX_DOL));
 assert(select_image(buf,&n)==1);
 assert(select_image(buf,&n)==0);
 assert(!install_release(&r,local,buf,MAX_DOL));
 assert(staged_image(&r,buf));
 assert(remove(HOME_DIR "slot1.try")==0);
 assert(select_image(buf,&n)==0);
 assert(!install_release(&r,local,buf,MAX_DOL));
 assert(staged_image(&r,buf));
 assert(select_image(buf,&n)==1);
 assert(confirm_image(BUILD_ID+1));
 assert(select_image(buf,&n)==1);
 FILE *f=fopen(HOME_DIR "slot1.dol","wb");assert(f);fclose(f);
 assert(select_image(buf,&n)==0);
 assert(remove(HOME_DIR "factory.sig")==0);
 assert(select_image(buf,&n)==-1);
 puts("Signed update, interruption, corruption, confirmation and rollback passed");
}
