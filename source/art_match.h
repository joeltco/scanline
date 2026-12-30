#include "arcade_art.h"
#include "catalog.h"
#include <strings.h>
#include <sys/stat.h>

static uint64_t lookup(int core, const char *name) {
  uint64_t key = UINT64_C(14695981039346656037) ^ core;
  while (*name)
    key = (key ^ (unsigned char)*name++) * UINT64_C(1099511628211);
  key &= ~UINT64_C(3);
  size_t lo = 0, hi = sizeof catalog / sizeof *catalog;
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    if (catalog[mid] < key)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo < sizeof catalog / sizeof *catalog && catalog[lo] - key <= 3
             ? catalog[lo]
             : 0;
}

match_t art_match(int core, const char *path) {
  match_t m = {0};
  if (!path || core == PCFPS || core == HOMEBREW || core == WIIWARE)
    return m;
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  const char *end = strrchr(base, '.');
  if (!end || end == base || end - base > ART_NAME - 16)
    return m;
  memcpy(m.name, base, end - base);
  if (core == ARCADE || core == ARCADE_TATE) {
    core = ARCADE;
    size_t i = 0;
    while (i < sizeof arcade_art / sizeof *arcade_art &&
           strcasecmp(m.name, arcade_art[i].id))
      i++;
    if (i == sizeof arcade_art / sizeof *arcade_art)
      return m;
    strcpy(m.name, arcade_art[i].label);
  }
  for (char *p = m.name; *p; ++p)
    if (strchr("&*:`<>?|", *p))
      *p = '_';
  uint64_t hit = lookup(core, m.name);
  if (!hit && core != ARCADE && !strpbrk(m.name, "([")) {
    // Untagged: accept a single common region candidate, never strip tags.
    const char *suffix[] = {" (World)", " (USA)", " (Europe)", " (Japan)",
                            " (USA, Europe)"};
    char *tail = m.name + strlen(m.name);
    const char *found = NULL;
    for (size_t i = 0; i < sizeof suffix / sizeof *suffix; i++) {
      strcpy(tail, suffix[i]);
      uint64_t candidate = lookup(core, m.name);
      if (!candidate)
        continue;
      if (found)
        return (match_t){0};
      found = suffix[i];
      hit = candidate;
    }
    strcpy(tail, found ? found : "");
  }
  m.mask = hit & 3;
  m.key = hit & ~UINT64_C(3);
  return m;
}

void art_path(char *dest, uint64_t key, int slot) {
  snprintf(dest, 96, ART_DIR "/%08x%08x-%d.m24", (unsigned)(key >> 32),
           (unsigned)key, slot);
}

static int cache_read(uint64_t key, int slot, image_t *img) {
  char path[96];
  art_path(path, key, slot);
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  int ok = fread(img, sizeof *img, 1, f) == 1 && fgetc(f) == EOF && !ferror(f);
  fclose(f);
  if (ok)
    for (int i = 0; i < 256; i++)
      img->palette[i] = be32(img->palette[i]);
  return ok;
}

unsigned art_missing(int core, const char *title, match_t m) {
  if (active != core) {
    thumbs_close();
    open_pack(core);
  }
  selected = game_hash(title);
  visible = present[0] = present[1] = false;
  load_pair();
  for (int i = 0; i < 2; i++)
    if (present[i] || ((m.mask >> i & 1) && cache_read(m.key, i, &pair[i])))
      m.mask &= ~(1u << i);
  return m.mask;
}
