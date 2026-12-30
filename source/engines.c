#include "engines.h"
#include "update.h"
#include <bearssl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zlib.h>

const Engine engines[ENGINE_COUNT] = {
#include "engine_list.inc"
};

// The modal dialog owns the network and SD until the operation returns.
static unsigned char buf[32768];
static unsigned char zout[32768];
static unsigned done;
static int fd, failed;
static Progress poll_ui;

static uint16_t le16(const unsigned char *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint32_t be32(const unsigned char *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int valid_wii_addr(uint32_t a) {
  return (a >= 0x80000000u && a < 0x81800000u) ||
         (a >= 0x90000000u && a < 0x94000000u);
}

static int valid_dol_header(const unsigned char hdr[256], unsigned file_size) {
  if (file_size < 256 || file_size > ENGINE_MAX_DOL_SIZE)
    return 0;
  uint32_t entry = be32(hdr + 0xE0);
  if (!entry || (entry & 3u) || !valid_wii_addr(entry))
    return 0;
  uint32_t bss_addr = be32(hdr + 0xD8);
  uint32_t bss_size = be32(hdr + 0xDC);
  if (bss_size && !valid_wii_addr(bss_addr))
    return 0;
  int active = 0, entry_ok = 0;
  for (int i = 0; i < 18; i++) {
    uint32_t off = be32(hdr + i * 4);
    uint32_t addr = be32(hdr + 0x48 + i * 4);
    uint32_t sz = be32(hdr + 0x90 + i * 4);
    if (!sz)
      continue;
    if (off < 256 || off > file_size || sz > file_size - off)
      return 0;
    if (!valid_wii_addr(addr))
      return 0;
    active++;
    if (i < 7 && entry >= addr && entry - addr < sz)
      entry_ok = 1;
  }
  return active > 0 && entry_ok;
}

static int missing(const char *path) {
  struct stat st;
#ifdef HW_RVL
  return stat(path, &st) < 0 && errno == ENOENT;
#else
  return lstat(path, &st) < 0 && errno == ENOENT;
#endif
}

static int has_free_space(uint64_t bytes) {
  struct statvfs fs;
  if (statvfs("sd:/", &fs))
    return -1;
  uint64_t block = fs.f_frsize ? fs.f_frsize : fs.f_bsize;
  return (uint64_t)fs.f_bavail * block >= bytes ? 1 : 0;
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

static int valid_dol_file(const char *path, unsigned *out_size,
                          unsigned char out_hash[32], int copy, Progress poll) {
  struct stat st;
  if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 256 ||
      st.st_size > (off_t)ENGINE_MAX_DOL_SIZE)
    return 0;
  unsigned total = (unsigned)st.st_size;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  br_sha256_context c;
  br_sha256_init(&c);
  unsigned n = 0;
  int header_ok = 0;
  while (n < total && !poll(copy ? n : 0)) {
    unsigned len = total - n < sizeof buf ? total - n : sizeof buf;
    if (fread(buf, 1, len, f) != len)
      break;
    if (n == 0) {
      if (len < 256 || !valid_dol_header(buf, total))
        break;
      header_ok = 1;
    }
    br_sha256_update(&c, buf, len);
    if (copy && write(fd, buf, len) != (ssize_t)len)
      break;
    n += len;
  }
  int ok = header_ok && n == total && fgetc(f) == EOF && !ferror(f);
  if (fclose(f) || !ok)
    return 0;
  if (out_size)
    *out_size = total;
  if (out_hash)
    br_sha256_out(&c, out_hash);
  return 1;
}

static int safe_zip_entry_name(const char *name, size_t len) {
  if (!len || len > 128)
    return 0;
  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)name[i];
    if (ch < 0x20 || ch == '/' || ch == '\\' || ch == ':')
      return 0;
    if (ch == '.' && i + 1 < len && name[i + 1] == '.')
      return 0;
  }
  return 1;
}

enum {
  EXTRACT_OK = 0,
  EXTRACT_BAD_ZIP = 1,
  EXTRACT_LOW_SPACE = 2,
  EXTRACT_WRITE_ERR = 3,
  EXTRACT_CANCELLED = 4,
};

static int extract_zip_dol(const char *zip_path, const char *expected_name,
                           int out_fd, unsigned *out_size,
                           unsigned char out_hash[32], Progress poll) {
  struct stat st;
  if (stat(zip_path, &st) || !S_ISREG(st.st_mode) || st.st_size < 22 ||
      st.st_size > (off_t)ENGINE_MAX_ZIP_SIZE)
    return EXTRACT_BAD_ZIP;
  unsigned zip_size = (unsigned)st.st_size;
  FILE *f = fopen(zip_path, "rb");
  if (!f)
    return EXTRACT_BAD_ZIP;

  // Locate End of Central Directory (EOCD) near the tail of the archive.
  unsigned tail_len = zip_size < sizeof buf ? zip_size : (unsigned)sizeof buf;
  unsigned tail_off = zip_size - tail_len;
  if (fseek(f, (long)tail_off, SEEK_SET) ||
      fread(buf, 1, tail_len, f) != tail_len) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  int eocd_pos = -1;
  for (int pos = (int)tail_len - 22; pos >= 0; pos--) {
    if (le32(buf + pos) == 0x06054b50u) {
      uint16_t comment_len = le16(buf + pos + 20);
      if ((unsigned)pos + 22u + comment_len == tail_len) {
        eocd_pos = pos;
        break;
      }
    }
  }
  if (eocd_pos < 0) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  const unsigned char *eocd = buf + eocd_pos;
  uint16_t disk_num = le16(eocd + 4);
  uint16_t cd_disk = le16(eocd + 6);
  uint16_t disk_entries = le16(eocd + 8);
  uint16_t total_entries = le16(eocd + 10);
  uint32_t cd_size = le32(eocd + 12);
  uint32_t cd_off = le32(eocd + 16);
  if (disk_num || cd_disk || !total_entries || disk_entries != total_entries ||
      total_entries > 64 || cd_off > tail_off + (unsigned)eocd_pos ||
      cd_size > (tail_off + (unsigned)eocd_pos) - cd_off) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }

  // Walk EVERY Central Directory entry: reject traversal anywhere, require
  // exactly one entry matching expected_name.
  if (fseek(f, (long)cd_off, SEEK_SET)) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  unsigned cd_pos = 0;
  int matched = 0;
  uint16_t m_flags = 0, m_method = 0, m_namelen = 0;
  uint32_t m_crc = 0, m_comp = 0, m_uncomp = 0, m_lfh_off = 0;
  size_t exp_len = strlen(expected_name);
  for (uint16_t idx = 0; idx < total_entries; idx++) {
    unsigned char cdh[46];
    if (cd_pos + 46 > cd_size || fread(cdh, 1, 46, f) != 46 ||
        le32(cdh) != 0x02014b50u) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    uint16_t flags = le16(cdh + 8);
    uint16_t method = le16(cdh + 10);
    uint32_t crc = le32(cdh + 16);
    uint32_t comp = le32(cdh + 20);
    uint32_t uncomp = le32(cdh + 24);
    uint16_t namelen = le16(cdh + 28);
    uint16_t extralen = le16(cdh + 30);
    uint16_t commentlen = le16(cdh + 32);
    uint32_t lfh_off = le32(cdh + 42);
    unsigned rec_len = 46u + namelen + extralen + commentlen;
    if (cd_pos + rec_len > cd_size || namelen == 0 || namelen > 128) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    char name[129];
    if (fread(name, 1, namelen, f) != namelen) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    name[namelen] = 0;
    if (!safe_zip_entry_name(name, namelen)) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    if ((extralen || commentlen) &&
        fseek(f, (long)(extralen + commentlen), SEEK_CUR)) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    cd_pos += rec_len;
    if (namelen == exp_len && !memcmp(name, expected_name, exp_len)) {
      matched++;
      m_flags = flags;
      m_method = method;
      m_namelen = namelen;
      m_crc = crc;
      m_comp = comp;
      m_uncomp = uncomp;
      m_lfh_off = lfh_off;
    }
  }
  if (matched != 1 || total_entries != 1 || (m_flags & 1u) ||
      (m_method != 0 && m_method != 8) || m_uncomp < 256 ||
      m_uncomp > ENGINE_MAX_DOL_SIZE || m_comp == 0 || m_comp > zip_size ||
      (m_method == 0 && m_comp != m_uncomp) || m_lfh_off > cd_off ||
      cd_off - m_lfh_off < 30u) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }

  // Verify Local File Header matches Central Directory.
  unsigned char lfh[30];
  if (fseek(f, (long)m_lfh_off, SEEK_SET) || fread(lfh, 1, 30, f) != 30 ||
      le32(lfh) != 0x04034b50u) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  uint16_t l_flags = le16(lfh + 6);
  uint16_t l_method = le16(lfh + 8);
  uint32_t l_crc = le32(lfh + 14);
  uint32_t l_comp = le32(lfh + 18);
  uint32_t l_uncomp = le32(lfh + 22);
  uint16_t l_namelen = le16(lfh + 26);
  uint16_t l_extralen = le16(lfh + 28);
  if (l_flags != m_flags || l_method != m_method || l_namelen != m_namelen) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  if (!(l_flags & 8u) &&
      (l_crc != m_crc || l_comp != m_comp || l_uncomp != m_uncomp)) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  uint64_t data_off = (uint64_t)m_lfh_off + 30u + l_namelen + l_extralen;
  if (data_off > cd_off || (uint64_t)cd_off - data_off < m_comp) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  char lname[129];
  if (fread(lname, 1, l_namelen, f) != l_namelen ||
      memcmp(lname, expected_name, l_namelen)) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }
  if (l_extralen && fseek(f, (long)l_extralen, SEEK_CUR)) {
    fclose(f);
    return EXTRACT_BAD_ZIP;
  }

  int sp = has_free_space((uint64_t)m_uncomp + 262144u);
  if (sp <= 0) {
    fclose(f);
    return sp == 0 ? EXTRACT_LOW_SPACE : EXTRACT_WRITE_ERR;
  }

  br_sha256_context sha;
  br_sha256_init(&sha);
  uLong crc = crc32(0L, Z_NULL, 0);
  unsigned written = 0, rem_comp = m_comp;
  int rc = EXTRACT_OK;

  if (m_method == 0) {
    while (rem_comp) {
      if (poll(written)) {
        rc = EXTRACT_CANCELLED;
        break;
      }
      unsigned take = rem_comp < sizeof buf ? rem_comp : (unsigned)sizeof buf;
      if (fread(buf, 1, take, f) != take) {
        rc = EXTRACT_BAD_ZIP;
        break;
      }
      if (write(out_fd, buf, take) != (ssize_t)take) {
        rc = EXTRACT_WRITE_ERR;
        break;
      }
      crc = crc32(crc, buf, take);
      br_sha256_update(&sha, buf, take);
      written += take;
      rem_comp -= take;
    }
  } else {
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
      fclose(f);
      return EXTRACT_BAD_ZIP;
    }
    int zrc = Z_OK;
    while (zrc != Z_STREAM_END) {
      if (poll(written)) {
        rc = EXTRACT_CANCELLED;
        break;
      }
      if (zs.avail_in == 0) {
        if (!rem_comp) {
          rc = EXTRACT_BAD_ZIP;
          break;
        }
        unsigned take =
            rem_comp < sizeof buf ? rem_comp : (unsigned)sizeof buf;
        if (fread(buf, 1, take, f) != take) {
          rc = EXTRACT_BAD_ZIP;
          break;
        }
        zs.next_in = buf;
        zs.avail_in = take;
        rem_comp -= take;
      }
      zs.next_out = zout;
      zs.avail_out = sizeof zout;
      zrc = inflate(&zs, Z_NO_FLUSH);
      if (zrc != Z_OK && zrc != Z_STREAM_END) {
        rc = EXTRACT_BAD_ZIP;
        break;
      }
      unsigned have = (unsigned)(sizeof zout - zs.avail_out);
      if (have > m_uncomp - written) {
        rc = EXTRACT_BAD_ZIP;
        break;
      }
      if (have) {
        if (write(out_fd, zout, have) != (ssize_t)have) {
          rc = EXTRACT_WRITE_ERR;
          break;
        }
        crc = crc32(crc, zout, have);
        br_sha256_update(&sha, zout, have);
        written += have;
      }
    }
    if (rc == EXTRACT_OK && (zrc != Z_STREAM_END || rem_comp || zs.avail_in))
      rc = EXTRACT_BAD_ZIP;
    inflateEnd(&zs);
  }
  fclose(f);
  if (rc != EXTRACT_OK)
    return rc;
  if (written != m_uncomp || (uint32_t)crc != m_crc)
    return EXTRACT_BAD_ZIP;
  *out_size = written;
  br_sha256_out(&sha, out_hash);
  return EXTRACT_OK;
}

int engine_scan(EngineScan *s, Progress poll) {
  memset(s, 0, sizeof *s);
  int count = 0;
  for (int i = 0; i < ENGINE_COUNT; i++) {
    const Engine *e = engines + i;
    s->peer[i] = -2;
    if (!missing(e->path))
      continue;
    count++;
    s->peer[i] = -1;
    for (int j = 0; j < ENGINE_COUNT; j++) {
      if (i == j)
        continue;
      if (e->buildbot) {
        if (engines[j].buildbot && !strcmp(e->buildbot, engines[j].buildbot) &&
            valid_dol_file(engines[j].path, NULL, NULL, 0, poll)) {
          s->peer[i] = j;
          break;
        }
      } else if (!engines[j].buildbot && !strcmp(e->sha, engines[j].sha) &&
                 read_file(engines[j].path, e, 0, poll)) {
        s->peer[i] = j;
        break;
      }
    }
    if (poll(0))
      return -1;
  }
  return count;
}

static int store(const void *src, size_t n) {
  if (poll_ui(done))
    return 0;
  if (write(fd, src, n) != (ssize_t)n) {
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

static int open_temp(const char *dir, unsigned i, char *tmp, size_t cap) {
  // Never open or remove another session's partial file.
  for (unsigned k = 0; k < 1000; k++) {
    snprintf(tmp, cap, "%s/.sl%02u%03u.tmp", dir, i, k);
    int handle = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (handle >= 0 || errno != EEXIST)
      return handle;
  }
  return -1;
}

static const char *commit_temp(const char *tmp, const char *dest) {
  if (!missing(dest)) {
    unlink(tmp);
    return "KEPT EXISTING";
  }
#ifdef HW_RVL
  // FatFs f_rename rejects existing destinations.
  if (rename(tmp, dest)) {
    unlink(tmp);
    return "SD RENAME FAILED";
  }
  return NULL;
#else
  int linked = !link(tmp, dest);
  unlink(tmp);
  return linked ? NULL : "SD LINK FAILED";
#endif
}

const char *engine_install(EngineScan *s, unsigned i, Progress poll) {
  if (i >= ENGINE_COUNT || s->peer[i] == -2)
    return "KEPT EXISTING";
  const Engine *e = engines + i;
  int peer = s->peer[i];
  if (poll(0))
    return "CANCELLED";
  uint64_t need = (uint64_t)e->size + 262144u;
  if (peer < 0 && e->buildbot)
    need += ENGINE_MAX_ZIP_SIZE;
  int sp = has_free_space(need);
  if (sp < 0)
    return "CHECK SD CARD";
  if (sp == 0)
    return "LOW SD SPACE";
  char dir[128], tmp[160], dtmp[160], asset[80];
  strcpy(dir, e->path);
  *strrchr(dir, '/') = 0;
  if (!ensure_dir("sd:/apps") || !ensure_dir(dir))
    return "CHECK SD FOLDER";
  if (!missing(e->path))
    return "KEPT EXISTING";

  if (peer >= 0) {
    fd = open_temp(dir, i, tmp, sizeof tmp);
    if (fd < 0)
      return "SD WRITE ERROR";
    done = failed = 0;
    poll_ui = poll;
    int ok = 0;
    unsigned src_size = 0, dst_size = 0;
    unsigned char src_hash[32], dst_hash[32];
    if (e->buildbot)
      ok = valid_dol_file(engines[peer].path, &src_size, src_hash, 1, poll);
    else
      ok = read_file(engines[peer].path, e, 1, poll);
    if (fsync(fd))
      failed = 1;
    if (close(fd))
      failed = 1;
    if (failed) {
      unlink(tmp);
      return "SD WRITE ERROR";
    }
    if (poll(done)) {
      unlink(tmp);
      return "CANCELLED";
    }
    if (!ok) {
      unlink(tmp);
      return "SD COPY FAILED";
    }
    int verified = e->buildbot
                       ? (valid_dol_file(tmp, &dst_size, dst_hash, 0, poll) &&
                          dst_size == src_size &&
                          !memcmp(src_hash, dst_hash, 32))
                       : read_file(tmp, e, 0, poll);
    if (!verified) {
      unlink(tmp);
      return "BAD FILE OR HASH";
    }
    return commit_temp(tmp, e->path);
  }

  if (e->buildbot) {
    const char *error = "TRANSFER FAILED";
    for (int attempt = 0; attempt < ENGINE_MAX_RETRIES; attempt++) {
      if (poll(0))
        return "CANCELLED";
      if (!missing(e->path))
        return "KEPT EXISTING";
      fd = open_temp(dir, i, tmp, sizeof tmp);
      if (fd < 0)
        return "SD WRITE ERROR";
      done = failed = 0;
      poll_ui = poll;
      unsigned zip_size = 0;
      int rc = engine_fetch_buildbot(e->buildbot, ENGINE_MAX_ZIP_SIZE,
                                     &zip_size, store, poll);
      if (fsync(fd))
        failed = 1;
      if (close(fd))
        failed = 1;
      if (failed) {
        unlink(tmp);
        return "SD WRITE ERROR";
      }
      if (poll(done)) {
        unlink(tmp);
        return "CANCELLED";
      }
      if (rc == ENGINE_FETCH_NOT_FOUND) {
        unlink(tmp);
        return "NOT PUBLISHED";
      }
      if (rc != ENGINE_FETCH_OK || !zip_size || done != zip_size) {
        unlink(tmp);
        error = "TRANSFER FAILED";
      } else {
        int out_fd = open_temp(dir, i, dtmp, sizeof dtmp);
        if (out_fd < 0) {
          unlink(tmp);
          return "SD WRITE ERROR";
        }
        unsigned dol_size = 0, verify_size = 0;
        unsigned char dol_hash[32], verify_hash[32];
        int ex = extract_zip_dol(tmp, e->buildbot, out_fd, &dol_size, dol_hash,
                                 poll);
        if (fsync(out_fd))
          ex = EXTRACT_WRITE_ERR;
        if (close(out_fd))
          ex = EXTRACT_WRITE_ERR;
        unlink(tmp);
        if (ex == EXTRACT_CANCELLED || poll(0)) {
          unlink(dtmp);
          return "CANCELLED";
        }
        if (ex == EXTRACT_LOW_SPACE) {
          unlink(dtmp);
          return "LOW SD SPACE";
        }
        if (ex == EXTRACT_WRITE_ERR) {
          unlink(dtmp);
          return "SD WRITE ERROR";
        }
        if (ex == EXTRACT_OK &&
            valid_dol_file(dtmp, &verify_size, verify_hash, 0, poll) &&
            verify_size == dol_size && !memcmp(verify_hash, dol_hash, 32))
          return commit_temp(dtmp, e->path);
        unlink(dtmp);
        error = "BAD ZIP OR DOL";
      }
#ifdef HW_RVL
      if (attempt + 1 < ENGINE_MAX_RETRIES && !poll(0))
        usleep(250000);
#endif
    }
    return error;
  }

  snprintf(asset, sizeof asset, "%s.dol", e->sha);
  const char *error = "TRANSFER FAILED";
  for (int attempt = 0; attempt < ENGINE_MAX_RETRIES; attempt++) {
    if (poll(0))
      return "CANCELLED";
    if (!missing(e->path))
      return "KEPT EXISTING";
    fd = open_temp(dir, i, tmp, sizeof tmp);
    if (fd < 0)
      return "SD WRITE ERROR";
    done = failed = 0;
    poll_ui = poll;
    int rc = engine_fetch(asset, e->size, store, poll);
    if (fsync(fd))
      failed = 1;
    if (close(fd))
      failed = 1;
    if (failed) {
      unlink(tmp);
      return "SD WRITE ERROR";
    }
    if (poll(done)) {
      unlink(tmp);
      return "CANCELLED";
    }
    if (rc == ENGINE_FETCH_NOT_FOUND) {
      unlink(tmp);
      return "NOT PUBLISHED";
    }
    if (rc == ENGINE_FETCH_OK && done == e->size &&
        read_file(tmp, e, 0, poll))
      return commit_temp(tmp, e->path);
    // Clean rollback of partial or corrupted temp file before any retry.
    unlink(tmp);
    error = (rc == ENGINE_FETCH_OK && done == e->size) ? "BAD FILE OR HASH"
                                                       : "TRANSFER FAILED";
#ifdef HW_RVL
    if (attempt + 1 < ENGINE_MAX_RETRIES && !poll(0))
      usleep(250000);
#endif
  }
  return error;
}
