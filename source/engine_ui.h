#include "engines.h"

static int engine_stop;
static const char *operation;
static unsigned progress_k;
static void engine_frame(void) {
  rot90 = tate_mode();
  fill(0, 0, rot90 ? TW : W, rot90 ? TH : H, C_BG);
  draw_card_frame(rot90 ? 20 : 60, rot90 ? 70 : 30, 200, 180,
                  "DOWNLOAD MISSING ENGINES", C_LINE, C_GOLD);
}
static void engine_line(int row, const char *str, int color) {
  narrow_center_in(rot90 ? 20 : 60, 200, (rot90 ? 70 : 30) + row, str, color);
}
static void engine_flip(void) {
  rot90 = false;
  flip();
}
static int engine_poll(unsigned bytes) {
  if (power_req || reset_req || (read_held() & K_B))
    engine_stop = 1;
  if (!engine_stop &&
      (progress_k == ~0u || (bytes && bytes / 1024 >= progress_k + 256))) {
    char line[40];
    progress_k = bytes / 1024;
    engine_frame();
    engine_line(46, operation, C_GOLD);
    snprintf(line, sizeof line, "%u KIB", progress_k);
    engine_line(80, line, C_TEXT);
    engine_line(126, pad_lay[4] ? "A CANCEL" : "B CANCEL", C_DIM);
    engine_flip();
  }
  return engine_stop;
}
static void engine_dialog(void) {
  bg_update_cancel();
  if (!sd_ok || wiilink_busy()) {
    strcpy(message, sd_ok ? "WIILINK BUSY" : "CHECK SD CARD");
    message_timer = 180;
    return;
  }
  wiilink_before_sd_io();
  wiilink_shutdown();
  EngineScan scan;
  int ids[ENGINE_COUNT], count = 0, pos = 0, released = 0;
  int confirm = 0, refresh = 1;
  const char *status = NULL;
  const char *ok = pad_lay[4] ? "B" : "A", *back = pad_lay[4] ? "A" : "B";
  char line[64], result[48];
  while (!power_req && !reset_req) {
    if (refresh) {
      operation = "SCANNING SD";
      progress_k = ~0u;
      engine_stop = 0;
      count = engine_scan(&scan, engine_poll);
      if (count < 0)
        break;
      int n = 0;
      for (int i = 0; i < ENGINE_COUNT; i++)
        if (scan.peer[i] != -2)
          ids[n++] = i;
      if (pos >= count)
        pos = 0;
      refresh = 0;
    }
    unsigned total = 0;
    for (int j = 0; j < count; j++)
      total += engines[ids[j]].size;
    engine_frame();
    if (confirm) {
      int i = ids[pos];
      engine_line(20, confirm == 2 ? "INSTALL ALL MISSING?" : engines[i].name,
                  C_TEXT);
      int files = confirm == 2 ? count : 1;
      snprintf(line, sizeof line, "%d FILE%s / %u KIB", files,
               files == 1 ? "" : "S",
               ((confirm == 2 ? total : engines[i].size) + 1023) / 1024);
      engine_line(45, line, C_GOLD);
      int gh_remote = 0, bb_remote = 0;
      for (int j = 0; j < count; j++) {
        if ((confirm == 2 || j == pos) && scan.peer[ids[j]] < 0) {
          if (engines[ids[j]].buildbot)
            bb_remote++;
          else
            gh_remote++;
        }
      }
      engine_line(69,
                  (gh_remote && bb_remote) ? "GITHUB + LIBRETRO BUILDBOT HTTPS"
                  : bb_remote              ? "BUILDBOT.LIBRETRO.COM HTTPS"
                  : gh_remote              ? "PUBLIC GITHUB HTTPS"
                                           : "VERIFIED SD COPY",
                  C_TEXT);
      engine_line(88,
                  (gh_remote && bb_remote) ? "240P CFG / STOCK CTRL ON LIBR"
                  : bb_remote              ? "240P CFG / STOCK RETROARCH CTRL"
                                           : "SHA-256 + CONFIGS + 240P",
                  C_GOLD);
      engine_line(116, "EXISTING FILES KEPT", C_DIM);
      snprintf(line, sizeof line, "%s INSTALL    %s CANCEL", ok, back);
    } else {
      snprintf(line, sizeof line, "%d MISSING  GITHUB + LIBRETRO", count);
      engine_line(12, count ? line : "ALL ENGINES INSTALLED", C_GOLD);
      int page = pos / 6 * 6;
      for (int j = page; j < count && j < page + 6; j++) {
        int i = ids[j];
        int x = rot90 ? 20 : 60;
        int y = (rot90 ? 70 : 30) + 29 + 14 * (j - page);
        int color = j == pos ? C_GREEN : C_TEXT;
        if (j == pos)
          narrow_text(x + 6, y, ">", color);
        narrow_text(x + 16, y, engines[i].name, color);
        snprintf(line, sizeof line, "%u KIB", (engines[i].size + 1023) / 1024);
        narrow_right(x + 138, y, line, color);
        narrow_right(x + 193, y,
                     scan.peer[i] >= 0      ? "SD"
                     : engines[i].buildbot  ? "LIBRETRO"
                                            : "GITHUB",
                     color);
      }
      const char *info = status;
      if (!info) {
        if (!count)
          info = "GAMES & BIOS SUPPLIED BY YOU";
        else if (scan.peer[ids[pos]] >= 0)
          info = "LOCAL SD SIBLING COPY";
        else if (engines[ids[pos]].buildbot)
          info = "LIBRETRO BUILDBOT (STOCK CTRL)";
        else
          info = "GITHUB CUSTOM (SHA-256 PINNED)";
      }
      engine_line(118, info, C_GOLD);
      snprintf(line, sizeof line, "%s VERIFY CONFIGS & 240P", ok);
      engine_line(139, count ? "UP/DOWN PICK   RIGHT ALL" : line, C_TEXT);
      snprintf(line, sizeof line, "%s %s    %s BACK", ok,
               count ? "REVIEW" : "CHECK", back);
    }
    engine_line(158, line, C_GOLD);
    engine_flip();
    int k = read_held() & (K_A | K_B | K_UP | K_DOWN | K_RIGHT | K_LEFT);
    if (!k) {
      if (released < 3)
        released++;
      continue;
    }
    int accept = released >= 3;
    released = 0;
    if (!accept || power_req || reset_req)
      continue;
    if (k == K_B) {
      if (!confirm)
        break;
      confirm = 0;
      continue;
    }
    if (confirm) {
      if (k != K_A)
        continue;
      int installed = 0, skipped = 0;
      engine_stop = 0;
      status = NULL;
      operation = "PREPARING CONFIGS";
      progress_k = ~0u;
      engine_poll(0);
      int support_ok = engine_ensure_support();
      if (!support_ok) {
        status = "CHECK SD CONFIGS";
      } else {
        for (int j = 0; j < count; j++) {
          int i = ids[j];
          if (confirm != 2 && j != pos)
            continue;
          operation = engines[i].name;
          progress_k = ~0u;
          const char *err = engine_install(&scan, i, engine_poll);
          if (err) {
            if (confirm == 2 && !strcmp(err, "NOT PUBLISHED")) {
              skipped++;
              continue;
            }
            status = err;
            pos = j - installed;
            break;
          }
          installed++;
          // A verified download also supplies any missing sibling destination.
          for (int m = j + 1; m < count; m++) {
            const Engine *cand = engines + ids[m];
            if ((engines[i].buildbot && cand->buildbot &&
                 !strcmp(engines[i].buildbot, cand->buildbot)) ||
                (!engines[i].buildbot && !cand->buildbot &&
                 !strcmp(engines[i].sha, cand->sha)))
              scan.peer[ids[m]] = i;
          }
        }
      }
      if (status)
        snprintf(result, sizeof result, "%d DONE / %s", installed, status);
      else if (skipped)
        snprintf(result, sizeof result, "%d DONE / %d N/A", installed, skipped);
      else
        snprintf(result, sizeof result, "%d DONE / VERIFIED", installed);
      status = result;
      refresh = 1;
      confirm = 0;
    } else if (k == K_A) {
      if (count)
        confirm = 1;
      else {
        status = engine_ensure_support() ? "CONFIGS & 240P OK"
                                         : "CHECK SD CONFIGS";
        refresh = 1;
      }
    } else if (k == K_RIGHT && count) {
      confirm = 2;
    } else if (count && (k == K_UP || k == K_DOWN)) {
      pos = (pos + count + (k == K_UP ? -1 : 1)) % count;
    }
  }
  wiilink_init();
  wiilink_after_sd_io();
  ab_swap_guard = true;
  wake_release = RELEASE_FRAMES;
}
