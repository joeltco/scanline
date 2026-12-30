// Host shims for the console update dialog. Use real signed slot operations.
#include "update.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>
typedef uint64_t u64;
enum { K_A = 1, K_B = 2 };
static unsigned char image[MAX_DOL];
#define APP_BASE image
static int sd_ok = 1, power_req, reset_req, pad_lay[5], message_timer,
           ab_swap_guard;
static char message[64];
static int step, choice, downloads, offline;
#define wiilink_busy() 0
#define wiilink_before_sd_io() ((void)0)
#define wiilink_shutdown() ((void)0)
#define wiilink_init() ((void)0)
#define wiilink_after_sd_io() ((void)0)
#define fatUnmount(a) ((void)0)
#define fatMountSimple(a, b) 1
int github_config(void) { return 1; }
int github_fetch(const char *path, void *dst, size_t n) {
  if (offline)
    return 0;
  int manifest = !strcmp(path, "latest/download/scanline.sig");
  if (!manifest)
    downloads++;
  FILE *f = fopen(manifest ? "new.sig" : "new.dol", "rb");
  assert(f && fread(dst, 1, n, f) == n);
  fclose(f);
  return 1;
}
static void update_card(const char *status, const Release *r,
                        const char *hint) {
  if (r)
    assert(!strcmp(hint, pad_lay[4] ? "B INSTALL     A CANCEL"
                                    : "A INSTALL     B CANCEL"));
}
static int read_held(void) {
  assert(++step <= 6);
  return step <= 2 ? K_A : step < 6 ? 0 : choice;
}
#include "dialog.inc"
int main(void) {
  offline = 1;
  check_updates();
  assert(!downloads && !step && !strcmp(message, "CHECK NETWORK AND CLOCK"));
  offline = 0;
  for (int i = 0; i < 2; i++) {
    pad_lay[4] = i;
    for (choice = K_B; choice <= 3; choice++) {
      step = 0;
      check_updates();
      assert(step == 6 && !downloads && !strcmp(message, "UPDATE CANCELLED"));
      assert(access(HOME_DIR "slot1.try", F_OK));
    }
  }
  choice = K_A;
  step = 0;
  check_updates();
  assert(downloads == 1 && !strcmp(message, "READY - RESTART TO TRY"));
  size_t n;
  assert(select_image(image, &n) == 1 && select_image(image, &n) == 0);
  puts("Update approval, swapped controls, cancellation, offline recovery and "
       "failed trial passed");
}
