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
static int can_install(const EngineScan *s, int i) {
  return s->peer[i] >= 0 || (s->peer[i] == -1 && s->available[i] == '1');
}
static void engine_dialog(void) {
  if (!sd_ok || wiilink_busy()) {
    strcpy(message, sd_ok ? "WIILINK BUSY" : "CHECK SD CARD");
    message_timer = 180;
    return;
  }
  wiilink_before_sd_io();
  wiilink_shutdown();
  EngineScan scan;
  int ids[ENGINE_COUNT], count = 0, pos = 0, released = 0;
  int query = 0, confirm = 0, refresh = 1;
  const char *status = NULL;
  const char *ok = pad_lay[4] ? "B" : "A", *back = pad_lay[4] ? "A" : "B";
  char line[64], result[40];
  while (!power_req && !reset_req) {
    if (refresh) {
      operation = "SCANNING SD";
      progress_k = ~0u;
      engine_stop = 0;
      EngineScan next;
      count = engine_scan(&next, engine_poll);
      if (count < 0)
        break;
      if (refresh == 2) {
        if (!strcmp(next.host, scan.host))
          memcpy(next.available, scan.available, ENGINE_COUNT);
      } else
        query = count && next.host[0];
      scan = next;
      int n = 0;
      for (int i = 0; i < ENGINE_COUNT; i++)
        if (scan.peer[i] != -2)
          ids[n++] = i;
      if (pos >= count)
        pos = 0;
      refresh = 0;
    }
    int ready = 0;
    unsigned total = 0;
    for (int j = 0; j < count; j++)
      if (can_install(&scan, ids[j])) {
        ready++;
        total += engines[ids[j]].size;
      }
    engine_frame();
    if (query) {
      engine_line(26, "CHECK PRIVATE BACKUP?", C_TEXT);
      engine_line(53, scan.host, C_GOLD);
      engine_line(78, "HTTPS / AVAILABILITY ONLY", C_DIM);
      engine_line(104, "NO SD LIST SENT", C_TEXT);
      snprintf(line, sizeof line, "%s CHECK    %s OFFLINE", ok, back);
    } else if (confirm) {
      int i = ids[pos];
      engine_line(20, confirm == 2 ? "INSTALL ALL AVAILABLE?" : engines[i].name,
                  C_TEXT);
      int files = confirm == 2 ? ready : 1;
      snprintf(line, sizeof line, "%d FILE%s / %u KIB", files,
               files == 1 ? "" : "S",
               ((confirm == 2 ? total : engines[i].size) + 1023) / 1024);
      engine_line(45, line, C_GOLD);
      int remote = 0;
      for (int j = 0; j < count; j++)
        if ((confirm == 2 || j == pos) && can_install(&scan, ids[j]) &&
            scan.peer[ids[j]] < 0)
          remote++;
      engine_line(69,
                  remote ? "HTTPS / REQUESTED PATHS SENT" : "VERIFIED SD COPY",
                  C_TEXT);
      if (remote)
        engine_line(88, scan.host, C_GOLD);
      engine_line(116, "EXISTING FILES KEPT", C_DIM);
      snprintf(line, sizeof line, "%s INSTALL    %s CANCEL", ok, back);
    } else {
      snprintf(line, sizeof line, "%d MISSING   %d AVAILABLE", count, ready);
      engine_line(12, line, C_GOLD);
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
        narrow_right(x + 144, y, line, color);
        narrow_right(x + 193, y,
                     scan.peer[i] >= 0       ? "SD"
                     : can_install(&scan, i) ? "HTTPS"
                                             : "N/A",
                     color);
      }
      engine_line(118,
                  status          ? status
                  : !count        ? "NO MISSING ENGINES"
                  : !scan.host[0] ? "NO PRIVATE HOST / SD ONLY"
                                  : "N/A = NO VERIFIED SOURCE",
                  C_GOLD);
      engine_line(139,
                  ready   ? "UP/DOWN PICK   RIGHT ALL"
                  : count ? "UP/DOWN BROWSE"
                          : "EXISTING FILES KEPT",
                  C_TEXT);
      snprintf(line, sizeof line, "%s %s    %s BACK", ok,
               count && can_install(&scan, ids[pos]) ? "REVIEW" : "RESCAN",
               back);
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
      if (!query && !confirm)
        break;
      query = confirm = 0;
      continue;
    }
    if (query) {
      if (k != K_A)
        continue;
      query = 0;
      operation = "CHECKING HTTPS";
      progress_k = ~0u;
      engine_stop = 0;
      status = engine_query(&scan, engine_poll) ? NULL
               : engine_stop                    ? "CANCELLED"
                                                : "CHECK HOST OR CLOCK";
    } else if (confirm) {
      if (k != K_A)
        continue;
      int installed = 0;
      engine_stop = 0;
      status = NULL;
      for (int j = 0; j < count; j++) {
        int i = ids[j];
        if ((confirm != 2 && j != pos) || !can_install(&scan, i))
          continue;
        operation = engines[i].name;
        progress_k = ~0u;
        status = engine_install(&scan, i, engine_poll);
        if (status) {
          pos = j - installed;
          break;
        }
        installed++;
        // A verified download may also supply another selected destination.
        for (int k = j + 1; k < count; k++)
          if (can_install(&scan, ids[k]) &&
              !strcmp(engines[i].sha, engines[ids[k]].sha))
            scan.peer[ids[k]] = i;
      }
      snprintf(result, sizeof result, "%d DONE / %s", installed,
               status ? status : "VERIFIED");
      status = result;
      refresh = 2;
      confirm = 0;
    } else if (k == K_A) {
      if (count && can_install(&scan, ids[pos]))
        confirm = 1;
      else {
        refresh = 1;
        status = NULL;
      }
    } else if (k == K_RIGHT && ready)
      confirm = 2;
    else if (count && (k == K_UP || k == K_DOWN))
      pos = (pos + count + (k == K_UP ? -1 : 1)) % count;
  }
  wiilink_init();
  wiilink_after_sd_io();
  ab_swap_guard = true;
  wake_release = RELEASE_FRAMES;
}
