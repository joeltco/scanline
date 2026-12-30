// Drive the actual modal with logical inputs and synthetic SD files.
#include "report.h"
#include "art.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
art_job art;
enum {
  K_A = 1,
  K_B = 2,
  K_LEFT = 4,
  K_RIGHT = 8,
  W = 320,
  H = 240,
  TW = 240,
  TH = 320,
  C_BG,
  C_GOLD,
  C_DIM,
  C_LINE,
  C_TEXT,
  RELEASE_FRAMES
};
static int sd_ok = 1, power_req, reset_req, rot90, pad_lay[5], ab_swap_guard,
           wake_release, message_timer;
static int step, key, disable, calls, preview;
static char message[64];
static int read_held(void) {
  assert(step < 16);
  step++;
  if (step <= 2)
    return K_A;
  if (step == 6 && REPORT_HOST[0])
    return K_RIGHT;
  if (step == 10 && disable)
    return K_LEFT;
  return step == (REPORT_HOST[0] ? (disable ? 14 : 10) : 6) ? key : 0;
}
#define wiilink_busy() 0
#define wiilink_init() ((void)0)
#define wiilink_shutdown() (calls++)
#define wiilink_before_sd_io() ((void)0)
#define wiilink_after_sd_io() ((void)0)
#define fill(...) ((void)0)
#define flip() ((void)0)
#define tate_mode() pad_lay[4]
static void frame(int x, int y, int w, int h) {
  assert(x >= 16 && y >= 16 && x + w <= (rot90 ? TW : W) - 16 &&
         y + h <= (rot90 ? TH : H) - 16);
}
#define draw_card_frame(x, y, w, h, ...) frame(x, y, w, h)
static void narrow_center_in(int x, int w, int y, const char *s, int c) {
  frame(x, y, w, 7);
  assert(strlen(s) * 6 <= w);
  if (strstr(s, "8000402C"))
    preview++;
}
#include "report_ui.h"
int main(int argc, char **argv) {
  assert(argc == 2);
  key = K_A;
  disable = !strcmp(argv[1], "disable");
  if (!strcmp(argv[1], "cancel"))
    key = K_B;
  if (!strcmp(argv[1], "both"))
    key = K_A | K_B;
  pad_lay[4] = key == K_A;
  report_dialog();
  if (!strcmp(argv[1], "invalid")) {
    assert(!step && !calls && !strcmp(message, "NO VALID MENU LOG"));
  } else {
    assert(preview >= 6 && preview == step);
    if (disable || key != K_A || !REPORT_HOST[0])
      assert(!calls && !strcmp(message, "REPORTING OFF"));
    else {
      assert(calls == 1);
      assert(!strcmp(message, !strcmp(argv[1], "send")
                                  ? "SENT ONCE - NOW OFF"
                                  : "UNCONFIRMED - NOW OFF"));
    }
  }
}
