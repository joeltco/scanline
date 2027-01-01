// Exercise the production GitHub engine modal with strict 16px overscan checks.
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
#define bg_update_cancel() ((void)0)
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
static int single, mixed, warning, local_copy, use_peer, reject_zip, saw_rejection;
static int check_line(const char *s) {
  saw_rejection |= !strcmp(s, "2 DONE / 1 BAD ZIP/DOL / 1 N/A");
  single |= !strcmp(s, "1 FILE / 2184 KIB");
  mixed |= !strcmp(s, "REPAIR 1 / KEEP .PREVIOUS");
  local_copy |= !strcmp(s, "LOCAL SD COPY");
  warning |= !strcmp(s, "PUBLIC GITHUB HTTPS");
  return 1;
}
#define narrow_center_in(x, w, y, s, c)                                        \
  assert(check_line(s) && strlen(s) * 6 <= (w) && (x) >= 16 &&                                  \
         (x) + (w) <= (rot90 ? TW : W) - 16 && (y) >= 16 &&                    \
         (y) + 8 <= (rot90 ? TH : H) - 16)
#define narrow_text(x, y, s, c)                                                \
  assert((x) >= 16 && (y) >= 16 && (y) + 8 <= (rot90 ? TH : H) - 16 && (c) > 0)
#define narrow_right(x, y, s, c)                                               \
  assert((x) <= (rot90 ? TW : W) - 16 && (y) >= 16 &&                          \
         (y) + 8 <= (rot90 ? TH : H) - 16)
static int keys[300], step, writes, skipped_404, support_calls, peer_copies;
static unsigned installed_mask;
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
// Present 4 missing engines:
//   0 (ECWOLF, GitHub), 1 (EDUKE32, 404 skip),
//   23 (MSX) and 24 (MSX2) share a pinned blueMSX DOL.
int engine_scan(EngineScan *s, Progress p) {
  (void)p;
  memset(s, 0, sizeof *s);
  int count = 0;
  for (int i = 0; i < ENGINE_COUNT; i++) {
    int want = (i == 0 || i == 1 || i == 23 || i == 24);
    if (!want || (use_peer && i == 24) || (installed_mask & (1u << i))) {
      s->peer[i] = -2;
    } else {
      s->peer[i] = use_peer && i == 23 ? 24 : -1;
      count++;
    }
  }
  if (s->peer[1] != -2) s->legacy[1] = "old";
  return count;
}
const char *engine_install(EngineScan *s, unsigned i, Progress p) {
  (void)p;
  // Simulate index 1 (EDUKE32) being NOT PUBLISHED (404): batch skips it cleanly!
  if (i == 1) {
    skipped_404++;
    return "NOT PUBLISHED";
  }
  if (reject_zip && i == 23) return "BAD ZIP OR DOL";
  if (s->peer[i] >= 0)
    peer_copies++;
  installed_mask |= (1u << i);
  writes++;
  return NULL;
}
#include "../source/engine_ui.h"
static void run(const char *seq, int exp_writes, int exp_skip, int exp_sup,
                int exp_peers) {
  memset(keys, 0, sizeof keys);
  keys[0] = keys[1] = K_A; // held key must be debounced
  step = writes = skipped_404 = support_calls = peer_copies = 0;
  installed_mask = 0;
  single = mixed = warning = local_copy = 0;
  for (int i = 0; seq[i]; i++)
    keys[5 + i * 6] = seq[i] == 'a'   ? K_A
                      : seq[i] == 'b' ? K_B
                      : seq[i] == 'r' ? K_RIGHT
                      : seq[i] == 'd' ? K_DOWN
                                      : K_A | K_B;
  engine_dialog();
  assert(writes == exp_writes && skipped_404 == exp_skip &&
         support_calls == exp_sup && peer_copies == exp_peers && ab_swap_guard);
}
int main(void) {
  for (orientation = 0; orientation <= 1; orientation++)
    for (pad_lay[4] = 0; pad_lay[4] <= 1; pad_lay[4]++) {
      run("b", 0, 0, 0, 0);          // immediate back
      run("abb", 0, 0, 0, 0);        // review GitHub single, cancel, back
      run("ddabb", 0, 0, 0, 0);      // review pinned blueMSX single, cancel, back
      assert(single && warning && !mixed && !local_copy);
      use_peer = 1;
      run("ddabb", 0, 0, 0, 0);
      assert(single && local_copy && !warning);
      use_peer = 0;
      run("rxbb", 0, 0, 0, 0);       // review all (includes repair), cancel, back
      assert(mixed && warning && !single);
      run("aab", 1, 0, 1, 0);        // single install index 0 (GitHub)
      run("ddaab", 1, 0, 1, 0);      // single install index 23 (pinned blueMSX)
      run("rab", 3, 1, 1, 1);        // batch install all: installs 0, 23, sibling-copies 24, skips 404 index 1
      reject_zip = 1;
      saw_rejection = 0;
      run("rab", 2, 1, 1, 0);
      assert(saw_rejection);
      reject_zip = 0;
      run("daab", 0, 1, 1, 0);       // single install index 1 returns NOT PUBLISHED
    }
  puts("Horizontal/TATE 16px overscan, pinned download and repair text, sibling propagation and 404 skip passed");
}
