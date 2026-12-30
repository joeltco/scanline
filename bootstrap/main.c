#include "app_booter_bin.h"
#include "launch.h"
#include "update.h"
#include <fat.h>
#include <gccore.h>
#include <sdcard/wiisd_io.h>
#include <string.h>
int main(void) {
  if ((u32)SYS_GetArena2Hi() > APP_BASE)
    SYS_SetArena2Hi((void *)APP_BASE);
  if (!fatMountSimple("sd", &__io_wiisd))
    return 1;
  size_t size = 0;
  int slot = select_image((void *)APP_BASE, &size);
  SYS_Report("Scanline boot slot=%d size=%u\n",slot,(unsigned)size);
  fatUnmount("sd:");
  if (slot < 0)
    return 1;
  DCFlushRange((void *)APP_BASE, size);
  memset((void *)COMMAND_BASE, 0, 32);
  DCFlushRange((void *)COMMAND_BASE, 32);
  *(vu32 *)GAME_FLAG = 0;
  DCFlushRange((void *)GAME_FLAG, 32);
  SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
  IRQ_Disable();
  void *dst = (void *)LOADER_BASE;
  memcpy(dst, app_booter_bin, app_booter_bin_size);
  DCFlushRange(dst, app_booter_bin_size);
  ICInvalidateRange(dst, app_booter_bin_size);
  ((void (*)(void))dst)();
  return 1;
}
