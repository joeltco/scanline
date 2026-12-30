// Every visit starts disabled. Consent applies only to this in-memory snapshot.
static void report_dialog(void) {
  Report r;
  const char *result = "REPORTING OFF";
  if (!sd_ok || wiilink_busy()) {
    result = sd_ok ? "WIILINK BUSY" : "CHECK SD CARD";
  } else if (!report_latest(&r)) {
    result = "NO VALID MENU LOG";
  } else {
    int released = 0, enabled = 0;
    for (;;) {
      if (power_req || reset_req)
        break;
      rot90 = tate_mode();
      int x = rot90 ? 20 : 60, y = rot90 ? 80 : 40;
      fill(0, 0, rot90 ? TW : W, rot90 ? TH : H, C_BG);
      draw_card_frame(x, y, 200, 160, "ONE CRASH REPORT", C_LINE, C_GOLD);
      narrow_center_in(x, 200, y + 12, r.build, C_TEXT);
      char line[48];
      snprintf(line, sizeof line, "EXCEPTION %u", r.exception);
      narrow_center_in(x, 200, y + 26, line, C_TEXT);
      snprintf(line, sizeof line, "PC %08X   LR %08X", r.pc, r.lr);
      narrow_center_in(x, 200, y + 40, line, C_TEXT);
      narrow_center_in(x, 200, y + 54, "RETURN ADDRESSES", C_DIM);
      snprintf(line, sizeof line, "%08X %08X %08X", r.frame[0], r.frame[1],
               r.frame[2]);
      narrow_center_in(x, 200, y + 68, line, C_TEXT);
      narrow_center_in(x, 200, y + 88, "JOEL ONLY / HTTPS", C_DIM);
      narrow_center_in(x, 200, y + 102,
                       REPORT_HOST[0] ? REPORT_HOST : "NO SERVER CONFIGURED",
                       C_GOLD);
      narrow_center_in(x, 200, y + 116,
                       enabled ? "LEFT TO DISABLE" : "REPORTING OFF", C_DIM);
      const char *ok = pad_lay[4] ? "B" : "A", *back = pad_lay[4] ? "A" : "B";
      if (enabled)
        snprintf(line, sizeof line, "%s SEND ONCE    %s CANCEL", ok, back);
      else if (REPORT_HOST[0])
        snprintf(line, sizeof line, "RIGHT ENABLE    %s BACK", back);
      else
        snprintf(line, sizeof line, "%s BACK", back);
      narrow_center_in(x, 200, y + 138, line, C_GOLD);
      rot90 = false;
      flip();
      int keys = read_held() & (K_A | K_B | K_LEFT | K_RIGHT);
      if (!keys) {
        if (released < 3)
          released++;
        continue;
      }
      if (released < 3) {
        released = 0;
        continue;
      }
      released = 0;
      if (keys == K_RIGHT && REPORT_HOST[0]) {
        enabled = 1;
        continue;
      }
      if (keys == K_LEFT) {
        enabled = 0;
        continue;
      }
      if (keys == K_A && enabled && REPORT_HOST[0] && !power_req &&
          !reset_req) {
        wiilink_before_sd_io();
        wiilink_shutdown();
        result =
            report_send(&r) ? "SENT ONCE - NOW OFF" : "UNCONFIRMED - NOW OFF";
        wiilink_init();
        wiilink_after_sd_io();
      }
      break;
    }
  }
  ab_swap_guard = true;
  wake_release = RELEASE_FRAMES;
  snprintf(message, sizeof message, "%s", result);
  message_timer = 300;
}
