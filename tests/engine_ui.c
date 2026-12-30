// Exercise the production public-GitHub engine modal with strict 16px overscan checks.
#include "../source/engines.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
enum { K_A = 1, K_B = 2, K_UP = 4, K_DOWN = 8, K_LEFT = 16, K_RIGHT = 32 };
enum {
  TW = 240,
  TH = 320,
  W = 320,
  H = 240,
  C_LINE,
  C_GOLD,
  C_BG,
  C_TEXT,
  C_GREEN,
  C_DIM
};
static int sd_ok = 1, rot90, power_req, reset_req, pad_lay[5], message_timer;
static int ab_swap_guard, wake_release, orientation;
static char message[64];
#define RELEASE_FRAMES 3
#define wiilink_busy() 0
#define wiilink_before_sd_io() ((void)0)
#define wiilink_shutdown() ((void)0)
#define wiilink_init() ((void)0)
#define wiilink_after_sd_io() ((void)0)
#define tate_mode() orientation
#define fill(...) ((void)0)
#define flip() ((void)0)
// Enforce strict 16px CRT overscan safe area in both 320x240 and TATE 240x320.
#define draw_card_frame(x, y, w, h, ...)                                       \
  assert((x) >= 16 && (x) + (w) <= (rot90 ? TW : W) - 16 && (y) >= 16 &&       \
         (y) + (h) <= (rot90 ? TH : H) - 16)
#define narrow_center_in(x, w, y, s, c)                                        \
  assert(strlen(s) * 6 <= (w) && (x) >= 16 &&                                  \
         (x) + (w) <= (rot90 ? TW : W) - 16 && (y) >= 16 &&                    \
         (y) + 8 <= (rot90 ? TH : H) - 16)
#define narrow_text(x, y, s, c)                                                \
  assert((x) >= 16 && (y) >= 16 && (y) + 8 <= (rot90 ? TH : H) - 16 && (c) > 0)
#define narrow_right(x, y, s, c)                                               \
  assert((x) <= (rot90 ? TW : W) - 16 && (y) >= 16 &&                          \
         (y) + 8 <= (rot90 ? TH : H) - 16)
static int keys[300], step, writes, skipped_404, support_calls, installed_mask;
static int read_held(void) {
  assert(step < 300);
  return keys[step++];
}
const Engine engines[ENGINE_COUNT] = {
#include "../source/engine_list.inc"
};
static int engine_ensure_support(void) {
  support_calls++;
  return 1;
}
int engine_scan(EngineScan *s, Progress p) {
  memset(s, 0, sizeof *s);
  int count = 0;
  for (int i = 0; i < ENGINE_COUNT; i++) {
    if (i >= 3 || (installed_mask & (1 << i))) {
      s->peer[i] = -2;
    } else {
      s->peer[i] = -1;
      count++;
    }
  }
  return count;
}
const char *engine_install(EngineScan *s, unsigned i, Progress p) {
  // Simulate index 1 being NOT PUBLISHED (404): batch must skip it and still install index 2!
  if (i == 1) {
    skipped_404++;
    return "NOT PUBLISHED";
  }
  installed_mask |= (1 << i);
  writes++;
  return NULL;
}
#include "../source/engine_ui.h"
static void run(const char *seq, int exp_writes, int exp_skip, int exp_sup) {
  memset(keys, 0, sizeof keys);
  keys[0] = keys[1] = K_A; // held key must be debounced
  step = writes = skipped_404 = support_calls = installed_mask = 0;
  for (int i = 0; seq[i]; i++)
    keys[5 + i * 6] = seq[i] == 'a'   ? K_A
                      : seq[i] == 'b' ? K_B
                      : seq[i] == 'r' ? K_RIGHT
                      : seq[i] == 'd' ? K_DOWN
                                      : K_A | K_B;
  engine_dialog();
  assert(writes == exp_writes && skipped_404 == exp_skip &&
         support_calls == exp_sup && ab_swap_guard);
}
int main(void) {
  for (orientation = 0; orientation <= 1; orientation++)
    for (pad_lay[4] = 0; pad_lay[4] <= 1; pad_lay[4]++) {
      run("b", 0, 0, 0);          // immediate back
      run("abb", 0, 0, 0);        // review single, cancel, back
      run("rxbb", 0, 0, 0);       // review all, ambiguous input ignored, cancel, back
      run("aab", 1, 0, 1);        // single install index 0
      run("rab", 2, 1, 1);        // batch install all: installs 0 & 2, skips 404 index 1
      run("daab", 0, 1, 1);       // single install index 1 returns NOT PUBLISHED
    }
  puts("Horizontal/TATE 16px overscan, A/B swap, debounce, single/batch install and 404 skip passed");
}
