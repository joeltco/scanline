#include "engines.h"
#include "update.h"
#include <bearssl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

const Engine engines[ENGINE_COUNT] = {
#include "engine_list.inc"
};

// The modal dialog owns the network and SD until the operation returns.
static unsigned char buf[32768];
static unsigned done;
static int fd, failed;
static Progress poll_ui;
static char *bits;

static int missing(const char *path) {
  struct stat st;
#ifdef HW_RVL
  return stat(path, &st) < 0 && errno == ENOENT;
#else
  return lstat(path, &st) < 0 && errno == ENOENT;
#endif
}

static int read_file(const char *path, const Engine *e, int copy,
                     Progress poll) {
  struct stat st;
  if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size != e->size)
    return 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  br_sha256_context c;
  br_sha256_init(&c);
  unsigned n = 0;
  while (n < e->size && !poll(copy ? n : 0)) {
    unsigned len = e->size - n < sizeof buf ? e->size - n : sizeof buf;
    if (fread(buf, 1, len, f) != len)
      break;
    br_sha256_update(&c, buf, len);
    if (copy && write(fd, buf, len) != len)
      break;
    n += len;
  }
  int ok = n == e->size && fgetc(f) == EOF && !ferror(f);
  if (fclose(f) || !ok)
    return 0;
  unsigned char hash[32];
  char hex[65];
  br_sha256_out(&c, hash);
  for (int i = 0; i < 32; i++)
    sprintf(hex + 2 * i, "%02x", hash[i]);
  return !strcmp(hex, e->sha);
}

int engine_scan(EngineScan *s, Progress poll) {
  memset(s, 0, sizeof *s);
  FILE *f = fopen(HOME_DIR "engines.txt", "rb");
  if (f) {
    char host[34];
    size_t n = fread(host, 1, sizeof host - 1, f);
    int valid = feof(f) && !ferror(f);
    fclose(f);
    while (n && (host[n - 1] == '\n' || host[n - 1] == '\r'))
      n--;
    host[n] = 0;
    if (valid && n && n < sizeof s->host && host[0] != '.' &&
        host[n - 1] != '.' && !strstr(host, "..") &&
        strspn(host, "abcdefghijklmnopqrstuvwxyz0123456789.-") == n)
      strcpy(s->host, host);
  }
  int count = 0;
  for (int i = 0; i < ENGINE_COUNT; i++) {
    const Engine *e = engines + i;
    s->peer[i] = -2;
    if (!missing(e->path))
      continue;
    count++;
    s->peer[i] = -1;
    for (int j = 0; j < ENGINE_COUNT; j++)
      if (i != j && !strcmp(e->sha, engines[j].sha) &&
          read_file(engines[j].path, e, 0, poll))
        s->peer[i] = j;
    if (poll(0))
      return -1;
  }
  return count;
}

static int receive_bits(const void *src, size_t n) {
  memcpy(bits, src, n);
  bits += n;
  return 1;
}

int engine_query(EngineScan *s, Progress poll) {
  char data[ENGINE_COUNT];
  bits = data;
  memset(s->available, 0, sizeof s->available);
  if (!s->host[0] ||
      !engine_fetch(s->host, "scanline-v1.idx", sizeof data, receive_bits,
                    poll) ||
      bits != data + sizeof data || poll(0))
    return 0;
  for (int i = 0; i < ENGINE_COUNT; i++)
    if (data[i] != '0' && data[i] != '1')
      return 0;
  memcpy(s->available, data, sizeof data);
  return 1;
}

static int store(const void *src, size_t n) {
  if (poll_ui(done))
    return 0;
  if (write(fd, src, n) != n) {
    failed = 1;
    return 0;
  }
  done += n;
  return 1;
}

static int ensure_dir(const char *p) {
  struct stat st;
  if (missing(p))
    return !mkdir(p, 0777);
#ifdef HW_RVL
  return !stat(p, &st) && S_ISDIR(st.st_mode);
#else
  return !lstat(p, &st) && S_ISDIR(st.st_mode);
#endif
}

const char *engine_install(EngineScan *s, unsigned i, Progress poll) {
  if (i >= ENGINE_COUNT || s->peer[i] == -2)
    return "KEPT EXISTING";
  const Engine *e = engines + i;
  int peer = s->peer[i];
  if (peer < 0 && (!s->host[0] || s->available[i] != '1'))
    return "NO SOURCE";
  if (poll(0))
    return "CANCELLED";
  struct statvfs fs;
  if (statvfs("sd:/", &fs))
    return "CHECK SD CARD";
  if ((uint64_t)fs.f_bavail * fs.f_frsize < e->size + 262144)
    return "LOW SD SPACE";
  char dir[128], tmp[160];
  strcpy(dir, e->path);
  *strrchr(dir, '/') = 0;
  if (!ensure_dir("sd:/apps") || !ensure_dir(dir))
    return "CHECK SD FOLDER";
  if (!missing(e->path))
    return "KEPT EXISTING";
  // Never open or remove another session's partial file.
  for (unsigned k = 0; k < 1000; k++) {
    snprintf(tmp, sizeof tmp, "%s/.sl%02u%03u.tmp", dir, i, k);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd >= 0 || errno != EEXIST)
      break;
  }
  if (fd < 0)
    return "SD WRITE ERROR";
  done = failed = 0;
  poll_ui = poll;
  int ok = peer >= 0
               ? read_file(engines[peer].path, e, 1, poll)
               : engine_fetch(s->host, e->path + 4, e->size, store, poll) &&
                     done == e->size;
  if (fsync(fd))
    failed = 1;
  if (close(fd))
    failed = 1;
  const char *error = failed                        ? "SD WRITE ERROR"
                      : !ok                         ? "TRANSFER FAILED"
                      : !read_file(tmp, e, 0, poll) ? "BAD FILE OR HASH"
                                                    : NULL;
  if (poll(done))
    error = "CANCELLED";
  if (!error) {
    if (!missing(e->path))
      error = "KEPT EXISTING";
#ifdef HW_RVL
    // FatFs f_rename rejects existing destinations.
    else if (rename(tmp, e->path))
      error = "SD RENAME FAILED";
    else
      return NULL;
#else
    else if (link(tmp, e->path))
      error = "SD LINK FAILED";
#endif
  }
  unlink(tmp);
  return error;
}
