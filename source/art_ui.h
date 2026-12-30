#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static unsigned char art_stack[96 * 1024] ATTRIBUTE_ALIGN(32);

static void art_dialog(void) {
  if (!sd_ok || wiilink_busy()) {
    strcpy(message, sd_ok ? "WIILINK BUSY" : "CHECK SD CARD");
    message_timer = 180;
    return;
  }
  const char *ok = pad_lay[4] ? "B" : "A", *back = pad_lay[4] ? "A" : "B";
  int released = 0, running = 0;
  lwp_t thread;
  art = (art_job){0};
  for (;;) {
    if (running && __atomic_load_n(&art.done, __ATOMIC_ACQUIRE)) {
      LWP_JoinThread(thread, NULL);
      running = 0;
      released = 0;
      wiilink_init();
      wiilink_after_sd_io();
    }
    if (power_req || reset_req) {
      if (!running)
        break;
      art.stop = 1;
    }
    rot90 = tate_mode();
    int x = rot90 ? 20 : 60, y = rot90 ? 91 : 51;
    fill(0, 0, rot90 ? TW : W, rot90 ? TH : H, C_BG);
    draw_card_frame(x, y, 200, 138, "DOWNLOAD MISSING THUMBNAILS", C_LINE,
                    C_GOLD);
    char line[64];
    if (!running && !art.result) {
      narrow_center_in(x, 200, y + 20, "ALL SUPPORTED SYSTEMS", C_TEXT);
      narrow_center_in(x, 200, y + 40, "HTTPS TO THUMBNAILS.LIBRETRO.COM",
                       C_GOLD);
      narrow_center_in(x, 200, y + 55, "ONE SYSTEM AND TITLE PER IMAGE",
                       C_TEXT);
      narrow_center_in(x, 200, y + 70, "NO FILES OR LIST SENT", C_TEXT);
      narrow_center_in(x, 200, y + 87, "SAVES TO SD  /  KEEPS YOUR ART", C_DIM);
      snprintf(line, sizeof line, "%s DOWNLOAD     %s SKIP", ok, back);
    } else {
      narrow_center_in(
          x, 200, y + 22,
          running ? (art.stop ? "STOPPING" : "CHECKING FOR MISSING ART")
                  : art.result,
          C_TEXT);
      snprintf(line, sizeof line, "%d CHECKED   %d SAVED", art.checked,
               art.saved);
      narrow_center_in(x, 200, y + 46, line, C_GREEN);
      snprintf(line, sizeof line, "%d REQUESTS   %d UNMATCHED", art.requests,
               art.missed);
      narrow_center_in(x, 200, y + 62, line, C_DIM);
      narrow_center_in(x, 200, y + 86, "RUN AGAIN TO RESUME", C_TEXT);
      snprintf(line, sizeof line, running ? "%s CANCEL" : "%s BACK", back);
    }
    fill(x + 12, y + 105, 176, 1, C_LINE);
    narrow_center_in(x, 200, y + 116, line, C_GOLD);
    rot90 = false;
    flip();
    int keys = read_held() & (K_A | K_B);
    if (!keys) {
      if (released < 3)
        released++;
      continue;
    }
    if (released < 3 || keys == (K_A | K_B)) {
      released = 0;
      continue;
    }
    released = 0;
    if (running) {
      if (keys == K_B)
        art.stop = 1;
      continue;
    }
    if (art.result)
      break;
    FILE *f = fopen("sd:/menu240/art-offered", "ab");
    if (f)
      fclose(f);
    if (keys == K_B)
      break;
    wiilink_before_sd_io();
    wiilink_shutdown();
    if (LWP_CreateThread(&thread, art_run, NULL, art_stack, sizeof art_stack,
                         65) < 0) {
      art.result = "CANNOT START DOWNLOAD";
      wiilink_init();
      wiilink_after_sd_io();
    } else
      running = 1;
  }
  ab_swap_guard = true;
  wake_release = RELEASE_FRAMES;
}
#endif
