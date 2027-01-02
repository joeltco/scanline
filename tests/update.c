#include "update.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
static unsigned char buf[MAX_DOL];
static int fault;
static const char *sig_file = "new.sig";
static int local(const char *path,void *dest,size_t n){
 int meta=!strcmp(path,"latest/download/scanline.sig");
 assert(meta||!strcmp(path,"download/v2.5.6/scanline.dol"));
 if(meta&&fault==4)return 0;
 FILE *f=fopen(meta?sig_file:"new.dol","rb");assert(f);
 assert(fread(dest,1,n,f)==n);fclose(f);
 if(fault==(meta?1:2))((unsigned char*)dest)[32]^=1;
 return meta||fault!=3;
}
int main(void){
 size_t n;Release r;UpdateNotify notify;char toast[64];

 /* 1. Background update notification state machine & P-256 verification tests */
 update_notify_reset(&notify);
 assert(notify.state == UPD_STATE_IDLE);
 assert(!update_notify_available(&notify));
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));

 /* Newer validly signed release -> notification + one-shot toast */
 sig_file = "new.sig"; fault = 0;
 assert(update_notify_check(&notify, local) == 1);
 assert(notify.state == UPD_STATE_AVAILABLE);
 assert(update_notify_available(&notify));
 assert(notify.version == BUILD_ID + 1);
 assert(!strcmp(notify.version_str, "V2.5.6"));
 assert(!strcmp(notify.toast_horiz, "UPDATE V2.5.6 AVAILABLE - SEL > SYSTEM"));
 assert(!strcmp(notify.toast_tate, "UPDATE V2.5.6 - SEL > SYSTEM"));
 assert(update_notify_take_toast(&notify, 0, toast, sizeof toast));
 assert(!strcmp(toast, "UPDATE V2.5.6 AVAILABLE - SEL > SYSTEM"));
 /* Second take returns 0 (no duplicate toast), badge remains available */
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));
 assert(update_notify_available(&notify));

 /* TATE toast formatting also verified */
 update_notify_set_available(&notify, BUILD_ID + 1, NULL);
 assert(update_notify_take_toast(&notify, 1, toast, sizeof toast));
 assert(!strcmp(toast, "UPDATE V2.5.6 - SEL > SYSTEM"));

 /* Same version signed release -> up to date, silent, clears prior badge */
 sig_file = "same.sig"; fault = 0;
 assert(update_notify_check(&notify, local) == 0);
 assert(notify.state == UPD_STATE_UP_TO_DATE);
 assert(!update_notify_available(&notify));
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));

 /* Older version signed release -> rejected silently */
 sig_file = "old.sig"; fault = 0;
 assert(update_notify_check(&notify, local) == -1);
 assert(notify.state == UPD_STATE_FAILED);
 assert(!update_notify_available(&notify));
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));

 /* Invalid / tampered signature on newer release -> rejected silently */
 sig_file = "new.sig"; fault = 1;
 assert(update_notify_check(&notify, local) == -1);
 assert(notify.state == UPD_STATE_FAILED);
 assert(!update_notify_available(&notify));
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));

 /* Network offline / unreachable -> silent & non-blocking */
 sig_file = "new.sig"; fault = 4;
 assert(update_notify_check(&notify, local) == -2);
 assert(notify.state == UPD_STATE_FAILED);
 assert(!update_notify_available(&notify));
 assert(!update_notify_take_toast(&notify, 0, toast, sizeof toast));

 /* Version formatting edge check */
 char vfmt[16];
 update_format_version(21012, vfmt);
 assert(!strcmp(vfmt, "V2.10.12"));

 /* 2. Existing signed update, interruption, corruption, confirmation and rollback */
 sig_file = "new.sig";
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
 puts("Auto-update notify, P-256 verification, signed update, confirmation and rollback passed");
}
