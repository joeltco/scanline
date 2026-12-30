// Exercise the production modal with fake held keys and no network.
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
#define draw_card_frame(x, y, w, h, ...)                                       \
  assert((x) >= 16 && (x) + w <= (rot90 ? TW : W) - 16 && (y) >= 16 &&         \
         (y) + h <= (rot90 ? TH : H) - 16)
#define narrow_center_in(x, w, y, s, c)                                        \
  assert(strlen(s) * 6 <= w && (y) >= 16 && (y) + 8 <= (rot90 ? TH : H) - 16)
#define narrow_text(x, y, s, c) assert((x) >= 16 && (y) >= 16 && (c) > 0)
#define narrow_right(x, y, s, c) assert((x) <= (rot90 ? TW : W) - 16)
static int keys[200], step, queries, writes;
static int read_held(void) {
  assert(step < 200);
  return keys[step++];
}
const Engine engines[ENGINE_COUNT] = {
#include "../source/engine_list.inc"
};
int engine_scan(EngineScan *s, Progress p) {
  memset(s, 0, sizeof *s);
  strcpy(s->host, "example.org");
  for (int i = 0; i < 31; i++)
    s->peer[i] = i < writes ? -2 : -1;
  return 31 - writes;
}
int engine_query(EngineScan *s, Progress p) {
  queries++;
  s->available[0] = s->available[1] = '1';
  return 1;
}
const char *engine_install(EngineScan *s, unsigned i, Progress p) {
  assert(i == (unsigned)writes && s->available[i] == '1');
  writes++;
  return NULL;
}
#include "../source/engine_ui.h"
static void run(const char *seq, int q, int w) {
  memset(keys, 0, sizeof keys);
  keys[0] = keys[1] = K_A;
  step = queries = writes = 0;
  for (int i = 0; seq[i]; i++)
    keys[5 + i * 4] = seq[i] == 'a'   ? K_A
                      : seq[i] == 'b' ? K_B
                      : seq[i] == 'r' ? K_RIGHT
                                      : K_A | K_B;
  engine_dialog();
  assert(queries == q && writes == w && ab_swap_guard);
}
int main(void) {
  for (orientation = 0; orientation <= 1; orientation++)
    for (pad_lay[4] = 0; pad_lay[4] <= 1; pad_lay[4]++) {
      run("bb", 0, 0);
      run("abb", 1, 0);
      run("aabb", 1, 0);
      run("arxbb", 1, 0);
      run("aaab", 1, 1);
      run("arab", 1, 2);
    }
  puts("Both orientations, held keys, ambiguous input, offline, review, "
       "cancellation, single and batch consent passed");
}
