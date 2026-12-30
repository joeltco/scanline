#include "update.h"
#include "trust.h"
#include <bearssl.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(Release) == 160, "manifest layout");
unsigned number(const unsigned char *p) {
  return ((unsigned)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}
static void digest(const void *data, size_t size, unsigned char out[32]) {
  br_sha256_context h;
  br_sha256_init(&h);
  br_sha256_update(&h, data, size);
  br_sha256_out(&h, out);
}
static int valid(const Release *r) {
  unsigned char h[32];
  if (memcmp(r->magic, "SCAN240A", 8) || number(r->size) < 256 ||
      number(r->size) > MAX_DOL || number(r->version) < BUILD_ID ||
      number(r->version) > 999999 || r->note[47])
    return 0;
  for (int i = 0; i < 47; i++)
    if (r->note[i] < 32 || r->note[i] > 126)
      return 0;
  digest(r, offsetof(Release, sig), h);
  br_ec_public_key pk = {BR_EC_secp256r1, point, sizeof point};
  return br_ecdsa_vrfy_raw_get_default()(br_ec_get_default(), h, sizeof h, &pk,
                                         r->sig, sizeof r->sig);
}
static int match(const Release *r, const void *data) {
  unsigned char h[32];
  digest(data, number(r->size), h);
  return !memcmp(h, r->hash, 32);
}
int check_release(Release *r, Fetch get) {
  if (!get("latest/download/scanline.sig", r, sizeof *r))
    return -2;
  if (!valid(r))
    return -1;
  return number(r->version) > BUILD_ID;
}
void update_format_version(unsigned version, char out[16]) {
  snprintf(out, 16, "V%u.%u.%u", version / 10000u, (version / 100u) % 100u,
           version % 100u);
}
void update_notify_reset(UpdateNotify *n) {
  if (!n)
    return;
  memset(n, 0, sizeof *n);
  n->state = UPD_STATE_IDLE;
}
void update_notify_set_available(UpdateNotify *n, unsigned version,
                                 const Release *r) {
  if (!n)
    return;
  update_notify_reset(n);
  if (version <= BUILD_ID || version > 999999u)
    return;
  n->state = UPD_STATE_AVAILABLE;
  n->version = version;
  update_format_version(version, n->version_str);
  snprintf(n->toast_horiz, sizeof n->toast_horiz,
           "UPDATE %s AVAILABLE - SEL > SYSTEM", n->version_str);
  snprintf(n->toast_tate, sizeof n->toast_tate, "UPDATE %s - SEL > SYSTEM",
           n->version_str);
  if (r)
    n->release = *r;
  n->toast_pending = 1;
}
int update_notify_check(UpdateNotify *n, Fetch get) {
  if (!n || !get)
    return -2;
  Release r;
  memset(&r, 0, sizeof r);
  int rc = check_release(&r, get);
  if (rc > 0) {
    update_notify_set_available(n, number(r.version), &r);
    return 1;
  }
  update_notify_reset(n);
  n->state = rc == 0 ? UPD_STATE_UP_TO_DATE : UPD_STATE_FAILED;
  return rc;
}
int update_notify_available(const UpdateNotify *n) {
  return n && n->state == UPD_STATE_AVAILABLE && n->version > BUILD_ID &&
         n->version_str[0] != 0;
}
int update_notify_take_toast(UpdateNotify *n, int tate, char *out, size_t cap) {
  if (!update_notify_available(n) || !n->toast_pending || !out || !cap)
    return 0;
  n->toast_pending = 0;
  snprintf(out, cap, "%s", tate ? n->toast_tate : n->toast_horiz);
  return 1;
}
#define SLOTS(ext)                                                             \
  {HOME_DIR "factory." ext, HOME_DIR "slot1." ext, HOME_DIR "slot2." ext}
static const char *const image[] = SLOTS("dol"),
                         *const manifest[] = SLOTS("sig"),
                         *const good[] = SLOTS("ok"),
                         *const pending[] = SLOTS("try");
static int read_exact(const char *path, void *data, size_t n) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  int ok = fread(data, 1, n, f) == n && fgetc(f) == EOF && !ferror(f);
  fclose(f);
  return ok;
}
static int write_exact(const char *path, const void *data, size_t n) {
  FILE *f = fopen(path, "wb");
  if (!f)
    return 0;
  int ok = fwrite(data, 1, n, f) == n;
  return fclose(f) == 0 && ok;
}
static int marked(const char *path, const Release *r) {
  unsigned char h[32];
  return read_exact(path, h, 32) && !memcmp(h, r->hash, 32);
}
static int metadata(int i, Release *r) {
  return read_exact(manifest[i], r, sizeof *r) && valid(r);
}
static int load(int i, const Release *r, void *data) {
  return read_exact(image[i], data, number(r->size)) && match(r, data);
}
// Consume a trial before handing off. Only the new menu can promote its own
// version.
int select_image(void *data, size_t *len) {
  Release r[3];
  unsigned v[3] = {0};
  int trial[3] = {0};
  for (int i = 0; i < 3; i++)
    if (metadata(i, &r[i])) {
      if (i && !marked(good[i], &r[i])) {
        if (!marked(pending[i], &r[i]))
          continue;
        trial[i] = 1;
      }
      v[i] = number(r[i].version);
    }
  for (;;) {
    int i = v[1] > v[0] ? 1 : 0;
    if (v[2] > v[i])
      i = 2;
    if (!v[i])
      return -1;
    v[i] = 0;
    if (trial[i] && remove(pending[i]))
      continue;
    if (load(i, &r[i], data)) {
      *len = number(r[i].size);
      return i;
    }
  }
}
int confirm_image(unsigned version) {
  Release r;
  for (int i = 0; i < 3; i++)
    if (metadata(i, &r) && number(r.version) == version) {
      if (!i || marked(good[i], &r))
        return 1;
      return write_exact(good[i], r.hash, 32) && marked(good[i], &r);
    }
  return 0;
}
static int clear_file(const char *p) {
  return remove(p) == 0 || errno == ENOENT;
}
const char *install_release(Release *r, Fetch get, void *buf,
                            uint64_t free_bytes) {
  if (!valid(r) || number(r->version) <= BUILD_ID)
    return "INVALID RELEASE";
  unsigned n = number(r->size);
  if (free_bytes < n + 512 * 1024)
    return "FREE MORE SD SPACE";
  int slot = 0;
  Release old;
  for (int i = 0; i < 3; i++)
    if (metadata(i, &old)) {
      if (i && marked(pending[i], &old))
        return "RESTART FIRST";
      if (number(old.version) == BUILD_ID && (!i || marked(good[i], &old)) &&
          load(i, &old, buf))
        slot = i == 1 ? 2 : 1;
    }
  if (!slot)
    return "CHECK BASE INSTALL";
  char path[64];
  unsigned v = number(r->version);
  snprintf(path, sizeof path, "download/v%u.%u.%u/scanline.dol", v / 10000,
           v / 100 % 100, v % 100);
  if (!get(path, buf, n))
    return "DOWNLOAD FAILED";
  if (!match(r, buf))
    return "BAD PAYLOAD HASH";
  // Never overwrite the running slot or factory. Publish trial marker last.
  if (!clear_file(pending[slot]) || !clear_file(good[slot]) ||
      !write_exact(image[slot], buf, n) || !load(slot, r, buf) ||
      !write_exact(manifest[slot], r, sizeof *r) || !metadata(slot, &old) ||
      memcmp(&old, r, sizeof old) || !write_exact(pending[slot], r->hash, 32) ||
      !marked(pending[slot], r))
    return "SD WRITE FAILED";
  return NULL;
}

int staged_image(const Release *r, void *buf) {
  Release stored;
  for (int i = 1; i <= 2; i++)
    if (metadata(i, &stored) && !memcmp(r, &stored, sizeof stored) &&
        marked(pending[i], r) && load(i, r, buf))
      return 1;
  return 0;
}
