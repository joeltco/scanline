#include "wii_crashlog.h"
#include <gccore.h>
#include <tuxedo/ppc/exception.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#ifndef CRASH_APP
#define CRASH_APP "menu240"
#endif
#ifndef CRASH_BUILD
#error Supply a unique CRASH_BUILD and preserve the ELF
#endif
#define MAGIC 0x57434c31u
#define BASE 0x9333f000u
#define IMAGE ((void *)0x93340000)
#define STUB ((void *)0x80001800)
#define DIR "sd:/crashlogs/"
typedef struct { u32 tick, hi, lo; } Event;
typedef struct {
    u32 magic, crc;
    char app[16], build[40];
    u32 id, dar, dsisr, epoch, tbhi, tblo;
    u32 pc, msr, cr, lr, ctr, xer, gpr[32];
    u32 stack[32], frames[24], count;
    Event events[16];
} Record;
_Static_assert(sizeof(Record)<=1024 && sizeof(CRASH_APP)<=16 && sizeof(CRASH_BUILD)<=40,"record");
static Record *const slots=(Record *)BASE;
static Event trail[16];
static u32 cursor, epoch;
static u64 start;
static volatile int busy;
static const void *recovery;
static unsigned length, image_len, image_crc;

static u64 ticks(void)
{
    u32 a,b,c;
    do { asm volatile("mftbu %0; mftb %1; mftbu %2":"=r"(a),"=r"(b),"=r"(c)); } while(a!=c);
    return (u64)a<<32|b;
}

static u32 crc32(const void *data, unsigned len)
{
    const u8 *p=data;
    u32 c=~0u;
    while(len--) {
        c^=*p++;
        for(int i=0;i<8;i++) c=(c>>1)^(0xedb88320u & -(c&1));
    }
    return ~c;
}

static u32 digest(const Record *r) { return crc32(r->app,sizeof *r-8); }
static int valid(const Record *r) { return r->magic==MAGIC && r->crc==digest(r); }

void crashlog_reserve(void)
{
    if ((u32)SYS_GetArena2Hi()>BASE) SYS_SetArena2Hi((void *)BASE);
}

void crashlog_recovery(const void *stub, unsigned size, unsigned image_size)
{
    recovery=NULL;
    if(!stub || !size || size>0x1000 || image_size<256 || image_size>0x90000) return;
    length=size;
    image_len=image_size;
    image_crc=crc32(IMAGE,image_size);
    recovery=stub;
}

void crashlog_input(uint64_t buttons)
{
    Event *last=&trail[(cursor-1)&15];
    if(cursor && last->hi==(buttons>>32) && last->lo==(u32)buttons) return;
    trail[cursor&15]=(Event){(u32)ticks(),buttons>>32,buttons};
    cursor++;
}

static int readable(u32 p)
{
    return !(p&3) && ((p>=0x80004000 && p<=0x817ffff8) ||
                       (p>=0x90002000 && p<=BASE-8));
}

static const char *kind(unsigned id)
{
    switch(id) {
    case 2:return "MachineCheck";
    case 3:return "DSI";
    case 4:return "ISI";
    case 6:return "Alignment";
    case 7:return "Program";
    case 8:return "FPU";
    case 12:return "SystemCall";
    case 13:return "Trace";
    case 19:return "Breakpoint";
    default:return "Exception";
    }
}

extern void VIDEO_SetFramebuffer(void *);
extern void __console_init(void *,int,int,int,int,int);
extern void __reload(void);

/* Tuxedo enters on the exception stack. No LWP, heap, FAT, IOS or
 * interrupt re-enable here. Commit even if a later stack read faults. */
static void commit_record(Record *r)
{
    r->crc=digest(r);
    DCFlushRange(r,sizeof *r);
    r->magic=MAGIC;
    DCFlushRange(r,32);
}

static void panic_handler(unsigned id,PPCContext *ctx)
{
    u32 dar,dsisr;
    asm volatile("mfspr %0,19; mfspr %1,18":"=r"(dar),"=r"(dsisr));
    if(busy) for(;;) asm volatile("nop");
    busy=1;
    u64 now=ticks();
    Record *r=slots;
    while(r<slots+3 && valid(r)) r++;
    memset(r,0,sizeof *r);
    strcpy(r->app,CRASH_APP);
    strcpy(r->build,CRASH_BUILD);
    r->id=id; r->dar=dar; r->dsisr=dsisr;
    r->epoch=epoch?epoch+(u32)((now-start)/60750000):0;
    r->tbhi=now>>32; r->tblo=now;
    r->pc=ctx->pc; r->msr=ctx->msr; r->cr=ctx->cr;
    r->lr=ctx->lr; r->ctr=ctx->ctr; r->xer=ctx->xer;
    memcpy(r->gpr,ctx->gpr,sizeof r->gpr);
    for(unsigned i=0;i<16;i++) r->events[i]=trail[(cursor+i)&15];
    commit_record(r);
    u32 sp=r->gpr[1];
    for(unsigned i=0;i<32 && readable(sp+i*4);i++)
        r->stack[i]=((volatile u32 *)sp)[i];
    while(readable(sp) && r->count<24) {
        u32 next=*(volatile u32 *)sp;
        if(next<=sp || !readable(next) || (next^sp)>>28) break;
        r->frames[r->count++]=((volatile u32 *)next)[1];
        sp=next;
    }
    commit_record(r);

    /* Same emergency XFB as libogc default_panic.o. */
    void *xfb=(void *)0xc1700000;
    VIDEO_SetFramebuffer(xfb);
    for(unsigned i=0;i<640*480/2;i++) ((volatile u32 *)xfb)[i]=0x10801080;
    __console_init(xfb,32,16,576,208,1280);
    kprintf("%s %s  %s (%u)\n",r->app,r->build,kind(id),id);
    kprintf("SRR0 %08x LR %08x DAR %08x DSISR %08x\n",r->pc,r->lr,dar,dsisr);
    kprintf("Stashed in MEM2. Keep power ON.\nNext boot saves " DIR "%s-latest.txt\n",r->app);
    kprintf("Reloading in 15 seconds...\n");
    u64 wait=ticks();
    while(ticks()-wait<15u*60750000u) asm volatile("nop");
    if(recovery && image_len<=0x90000 && length<=0x1000 && crc32(IMAGE,image_len)==image_crc) {
        memcpy(STUB,recovery,length);
        DCFlushRange(STUB,length);
        ICInvalidateRange(STUB,length);
    }
    if(!memcmp(STUB,"\x48\x00\x00\x10STUBHAXXM240",16))
        ((void (*)(void))0x80001810)();
    __reload();
    for(;;);
}

/* Strong definition replaces libogc's weak startup hook, leaving its
 * dispatch table, IRQ handlers and reset button callback intact. */
void __SYS_InstallPanicHandler(void) { PPCExcptCurPanicFn=panic_handler; }

static int save(const Record *r,const char *path)
{
    FILE *f=fopen(path,"wb");
    if(!f) return 0;
    fprintf(f,"APP %s\nBUILD %s\nUNIX %u\nTIMEBASE %08x%08x\nEXCEPTION %u %s\n",
        r->app,r->build,r->epoch,r->tbhi,r->tblo,r->id,kind(r->id));
    fprintf(f,"SRR0 %08x\nSRR1 %08x\nDAR %08x\nDSISR %08x\nLR %08x\nCTR %08x\nCR %08x\nXER %08x\n",
        r->pc,r->msr,r->dar,r->dsisr,r->lr,r->ctr,r->cr,r->xer);
    for(unsigned i=0;i<32;i++) fprintf(f,"GPR%u %08x\n",i,r->gpr[i]);
    for(unsigned i=0;i<32;i++) fprintf(f,"STACK %08x %08x\n",r->gpr[1]+4*i,r->stack[i]);
    for(unsigned i=0;i<r->count;i++) fprintf(f,"RETURN %08x\n",r->frames[i]);
    for(unsigned i=0;i<16;i++) {
        const Event *e=r->events+i;
        if(e->tick) fprintf(f,"INPUT %08x %08x%08x\n",e->tick,e->hi,e->lo);
    }
    fprintf(f,"CRC32 %08x\n",r->crc);
    int ok=!fflush(f) && !ferror(f);
    return !fclose(f) && ok;
}

void crashlog_mounted(void)
{
    epoch=time(NULL); start=ticks();
    for(Record *r=slots;r<slots+4;r++) {
        if(!valid(r) || r->count>24 || r->app[15] || r->build[39] ||
           strspn(r->app,"abcdefghijklmnopqrstuvwxyz0123456789")!=strlen(r->app)) continue;
        char name[128];
        mkdir("sd:/crashlogs",0777);
        snprintf(name,sizeof name,DIR "%s-%u-%08x-%08x.txt",r->app,r->epoch,r->tblo,r->crc);
        if(!save(r,name)) continue;
        snprintf(name,sizeof name,DIR "%s-latest.txt",r->app);
        if(!save(r,name)) continue;
        SYS_Report("crashlog: saved %s\n",name);
        r->magic=0;
        DCFlushRange(r,32);
    }
}
