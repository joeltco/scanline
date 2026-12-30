#include "art.h"
#include <errno.h>
#include <png.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

art_job art;
static int core;
static unsigned char png_data[384 * 1024];
static image_t image;
static uint64_t seen[8192];

static const char *const systems_art[CORES] = {
    [0] = "Nintendo - Nintendo Entertainment System",
    [1] = "Nintendo - Super Nintendo Entertainment System",
    [2] = "Nintendo - Game Boy",
    [3] = "Sega - Mega Drive - Genesis",
    [4] = "Sony - PlayStation",
    [5] = "MAME",
    [6] = "Sega - Game Gear",
    [7] = "SNK - Neo Geo Pocket",
    [8] = "NEC - PC Engine - TurboGrafx 16",
    [9] = "NEC - PC Engine SuperGrafx",
    [10] = "Sega - Master System - Mark III",
    [11] = "Atari - 2600",
    [12] = "Atari - 7800",
    [13] = "Atari - Lynx",
    [14] = "Bandai - WonderSwan Color",
    [15] = "Microsoft - MSX",
    [16] = "Microsoft - MSX2",
    [17] = "Atari - 5200",
    [19] = "Nintendo - Family Computer Disk System",
    [20] = "Nintendo - Game Boy Color",
    [21] = "Nintendo - Game Boy Advance",
    [22] = "Sega - Mega-CD - Sega CD",
    [23] = "SNK - Neo Geo Pocket Color",
    [25] = "MAME",
};

static uint32_t color(int r, int g, int b) {
  unsigned y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
  unsigned cb = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
  unsigned cr = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
  uint32_t c = y << 24 | cb << 16 | y << 8 | cr;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
  return __builtin_bswap32(c);
#else
  return c;
#endif
}

// Stream only noninterlaced images, cap both dimensions and all ancillary data.
static size_t left, offset;
static void read_png(png_structp p, png_bytep dst, png_size_t n) {
  if (n > left)
    png_error(p, "short PNG");
  memcpy(dst, png_data + offset, n);
  offset += n;
  left -= n;
}
static int decode(size_t len) {
  png_structp p =
      png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  if (!p)
    return 0;
  png_infop info = png_create_info_struct(p);
  if (!info || setjmp(png_jmpbuf(p))) {
    png_destroy_read_struct(&p, &info, NULL);
    return 0;
  }
  left = len;
  offset = 0;
  png_set_read_fn(p, png_data, read_png);
  png_set_user_limits(p, 768, 768);
  png_set_chunk_malloc_max(p, 65536);
  png_set_chunk_cache_max(p, 32);
  png_set_keep_unknown_chunks(p, PNG_HANDLE_CHUNK_NEVER, NULL, -1);
  png_read_info(p, info);
  int w = png_get_image_width(p, info), h = png_get_image_height(p, info);
  if (png_get_interlace_type(p, info))
    png_error(p, "interlace");
  png_set_expand(p);
  png_set_strip_16(p);
  png_set_gray_to_rgb(p);
  png_set_strip_alpha(p);
  png_read_update_info(p, info);
  if (png_get_rowbytes(p, info) != 3 * w)
    png_error(p, "format");
  int dw = THUMB_W, dh = THUMB_H;
  if (w * dh > h * dw)
    dh = (h * dw + w / 2) / w;
  else
    dw = (w * dh + h / 2) / h;
  if (!dw || !dh)
    png_error(p, "aspect");
  memset(&image, 0, sizeof image);
  image.palette[0] = color(25, 23, 21);
  // Box average each source footprint, keep exact colors until palette fills.
  unsigned sums[THUMB_W][4] = {0};
  unsigned char row[768 * 3], rgb[256][3];
  int used = 1;
  for (int y = 0; y < h; y++) {
    png_read_row(p, row, NULL);
    for (int x = 0; x < w; x++) {
      unsigned *s = sums[x * dw / w];
      for (int k = 0; k < 3; k++)
        s[k] += row[3 * x + k];
      s[3]++;
    }
    for (int v = y * dh / h; v < (y + 1) * dh / h; v++) {
      unsigned char *dst = image.pixels + ((THUMB_H - dh) / 2 + v) * THUMB_W +
                           (THUMB_W - dw) / 2;
      for (int x = 0; x < dw; x++) {
        unsigned *s = sums[x];
        if (!s[3])
          s = sums[(x * w / dw) * dw / w];
        int r = s[0] / s[3], g = s[1] / s[3], b = s[2] / s[3], best = 1,
            dist = 200000;
        for (int j = 1; j < used; j++) {
          int dr = r - rgb[j][0], dg = g - rgb[j][1], db = b - rgb[j][2];
          int d = dr * dr + dg * dg + db * db;
          if (d < dist) {
            best = j;
            dist = d;
            if (!d)
              break;
          }
        }
        if (dist > 60 && used < 256) {
          best = used++;
          rgb[best][0] = r;
          rgb[best][1] = g;
          rgb[best][2] = b;
          image.palette[best] = color(r, g, b);
        }
        dst[x] = best;
      }
    }
    if (y * dh / h != (y + 1) * dh / h)
      memset(sums, 0, sizeof sums);
  }
  png_read_end(p, NULL);
  png_destroy_read_struct(&p, &info, NULL);
  return 1;
}

static int save_image(uint64_t key, int slot) {
  char path[96], tmp[104];
  art_path(path, key, slot);
  snprintf(tmp, sizeof tmp, "%s.part", path);
  FILE *f = fopen(tmp, "wb");
  if (!f)
    return 0;
  int ok = fwrite(&image, sizeof image, 1, f) == 1;
  if (fclose(f) || !ok || art.stop)
    return 0;
  struct stat st;
  if (!stat(path, &st))
    return 0;
  return errno == ENOENT && !rename(tmp, path);
}

static char *encode(char *out, const char *s) {
  while (*s) {
    unsigned char c = *s++;
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
        (c >= 'A' && c <= 'Z') || strchr("-_.~", c))
      *out++ = c;
    else {
      sprintf(out, "%%%02X", c);
      out += 3;
    }
  }
  *out = 0;
  return out;
}

static int visit(const char *path, const char *title) {
  if (art.stop)
    return 0;
  art.checked++;
  match_t m = art_match(core, path);
  if (!m.mask) {
    art.missed++;
    return 1;
  }
  char display[192];
  if (!title) {
    rom_display_name(display, sizeof display, path);
    title = display;
  }
  unsigned mask = art_missing(core, title, m);
  for (int slot = 0; slot < 2; slot++) {
    if (!(mask >> slot & 1))
      continue;
    uint64_t id = m.key + slot + 1;
    unsigned pos = (id >> 16) % 8192;
    int count = 0;
    while (seen[pos] && seen[pos] != id) {
      if (++count == 8192) {
        art.result = "BATCH FULL - RUN AGAIN";
        return 0;
      }
      pos = (pos + 1) % 8192;
    }
    if (seen[pos])
      continue;
    seen[pos] = id;
    struct statvfs st;
    if (statvfs("sd:/", &st) ||
        (uint64_t)st.f_bavail * (st.f_frsize ? st.f_frsize : st.f_bsize) <
            1048576) {
      art.result = "CHECK SD FREE SPACE";
      return 0;
    }
    char url[1024];
    char *p = encode(url, systems_art[core]);
    p += sprintf(p, "/Named_%s/", slot ? "Snaps" : "Titles");
    strcpy(encode(p, m.name), ".png");
    // Serial requests with a minimum gap. Stop on service or TLS failure.
    if (art.requests)
      for (int j = 0; j < 20 && !art.stop; j++)
        usleep(50000);
    if (art.stop)
      return 0;
    art.requests++;
    int n = art_fetch(url, png_data, sizeof png_data);
    if (art.stop)
      return 0;
    if (!n) {
      art.result = "CHECK NETWORK OR CLOCK";
      return 0;
    }
    if (n < 0 || !decode(n)) {
      art.missed++;
      continue;
    }
    if (!save_image(m.key, slot)) {
      art.result = "CHECK SD WRITE ACCESS";
      return 0;
    }
    art.saved++;
  }
  return 1;
}

void *art_run(void *arg) {
  memset(seen, 0, sizeof seen);
  mkdir("sd:/menu240/thumbs", 0777);
  if (mkdir(ART_DIR, 0777) && errno != EEXIST)
    art.result = "CHECK SD WRITE ACCESS";
  int incomplete = 0;
  for (core = 0; core < CORES && !art.stop && !art.result; core++) {
    if (!systems_art[core])
      continue;
    for (int i = 0; !i || folder_name(core, i); i++) {
      if (core == ARCADE && i != 1)
        continue;
      if (scan_roms(core, i, visit))
        incomplete = 1;
      if (art.stop || art.result)
        break;
    }
  }
  thumbs_close();
  art_disconnect();
  if (art.stop)
    art.result = "STOPPED - RESUME IN SYSTEM";
  if (!art.result)
    art.result = incomplete     ? "DONE - CHECK ROM FOLDERS"
                 : !art.checked ? "NO SUPPORTED GAMES"
                 : art.requests ? "DOWNLOAD COMPLETE"
                                : "NO MATCHING ART NEEDED";
  __atomic_store_n(&art.done, 1, __ATOMIC_RELEASE);
  return NULL;
}
