#include "engines.h"
#include "launch.h"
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

static int valid_dol_header(const unsigned char hdr[256], unsigned file_size) {
  if (file_size < 256 || file_size > LOADER_BASE - APP_BASE)
    return 0;
  uint32_t entry = be32(hdr + 0xE0);
  if (!entry || (entry & 3u) || !launch_range_ok(entry, 4))
    return 0;
  uint32_t bss_addr = be32(hdr + 0xD8);
  uint32_t bss_size = be32(hdr + 0xDC);
  if (bss_size && !launch_range_ok(bss_addr, bss_size))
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
    if (!launch_range_ok(addr, sz))
      return 0;
    active++;
    if (i < 7 && entry >= addr && sz >= 4 && entry - addr <= sz - 4)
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

static int file_digest(const char *path, unsigned size, char hex[65], int copy,
                     Progress poll) {
  struct stat st;
#ifdef HW_RVL
  int err = stat(path, &st);
#else
  int err = lstat(path, &st);
#endif
  if (err || !S_ISREG(st.st_mode) || st.st_size < 1 ||
      st.st_size > ENGINE_MAX_DOL_SIZE || (size && st.st_size != size))
    return 0;
  size = st.st_size;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  br_sha256_context c;
  br_sha256_init(&c);
  unsigned n = 0;
  while (n < size && !poll(copy ? n : 0)) {
    unsigned len = size - n < sizeof buf ? size - n : sizeof buf;
    if (fread(buf, 1, len, f) != len)
      break;
    br_sha256_update(&c, buf, len);
    if (copy && write(fd, buf, len) != len)
      break;
    n += len;
  }
  int ok = n == size && fgetc(f) == EOF && !ferror(f);
  if (fclose(f) || !ok)
    return 0;
  unsigned char hash[32];

  br_sha256_out(&c, hash);
  for (int i = 0; i < 32; i++)
    sprintf(hex + 2 * i, "%02x", hash[i]);
  return 1;
}

static int read_file(const char *path, const Engine *e, int copy, Progress poll) {
  char hex[65];
  return file_digest(path, e->size, hex, copy, poll) && !strcmp(hex, e->sha);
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

// Limit replacement to observed public/legacy builds at their original destinations.
static const char *legacy_hash(const Engine *e, const char *digest) {
  static const struct { const char *target, *old; } known[] = {
    /* EDuke32 MIT-host repairs old Dec 29 RetroArch build & v2.4.3..v2.4.6 MIT-host */
    {"182850eac1c317c504d352dfa3aa359d830bfd76d0a6de7330d3b27211dd37de",
     "55aca4c8648f0fc8d8c8542fdee36f1ef2e8d3faf346e5fe2c9b4134917258ae"},
    {"182850eac1c317c504d352dfa3aa359d830bfd76d0a6de7330d3b27211dd37de",
     "ceeea772a10de7fc8d2509ee749ebdbd88116ed33c46acf25210e84eac1c97fc"},
    {"182850eac1c317c504d352dfa3aa359d830bfd76d0a6de7330d3b27211dd37de",
     "d0dd748071905c97e6d9225f8b5bdef1c6cb57a6f8f7d85b94652b7f63dd5b6b"},
    /* NBlood MIT-host repairs old Dec 29 RetroArch build & v2.4.3..v2.4.6 MIT-host */
    {"30ca96147c1b955e72178edd15d51542763d30243cb5585f8d4abbdec4da7186",
     "8e5d2082fd3f13395a0fd0e568c55d9953f2e112654ac74b8500eda2490facd9"},
    {"30ca96147c1b955e72178edd15d51542763d30243cb5585f8d4abbdec4da7186",
     "8dcc95c22e5a1ebea61f87fb0ab6b0b44371c6468b9d7a7c1cb5142b8b2e03e0"},
    {"30ca96147c1b955e72178edd15d51542763d30243cb5585f8d4abbdec4da7186",
     "feaba51f608898259381187ccc56471364c9fa52fcdf413d7d0a600deeba1db1"},
    /* VoidSW MIT-host repairs old Dec 29 RetroArch build & v2.4.3..v2.4.6 MIT-host */
    {"33b91cb13996cc5a019951eedf53e8156de60be347765659a6b37348b791b0ed",
     "0c1d4b5474312026ff4af3b367b3c723e68e9d6ae105d3860d140847ef37e77b"},
    {"33b91cb13996cc5a019951eedf53e8156de60be347765659a6b37348b791b0ed",
     "c9429c1d21c9de668b68d02a127e9c9d21df385247fe95812a7f5110034992a1"},
    {"33b91cb13996cc5a019951eedf53e8156de60be347765659a6b37348b791b0ed",
     "ca85c649e3ee5e3627995d37a02683a11cf607b63b65b8f7ac56d0a9b8335bd0"},
    /* Stella2014 MIT-host repairs Dec 22 RetroArch, buildbot nightlies & v2.4.3..v2.4.6 MIT-host */
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "b76492f522352102fd072d1d10d8711afb09d7cb2130121118aa35c0848c127d"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "a68d34c9bbf77d2ca5e30a6de49cf5592ed3101771002a9d89d0e99ccb8f70f9"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "2ac9ed462f5ffc99573177cb83a62e60bade4aedd4965ca0eeb706cc204ce651"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "42e0febd8f3c748d85b430c96cd161a27876a3d3d37f5cb06ca3d515bb0cd49d"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "f65d3ce50e3991d0b6eb78bf4c4c12a52cd61f2d15774baa34b46ce41eff1f26"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "04aa7dc6404080b556f77d4c68663e31f2225d22ca6b582c71ad7ae848911a7a"},
    {"9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328",
     "0143d0475de7844ba81de937d0b6410194435a2150f1c946ebf08a7322adb743"},
    /* blueMSX MIT-host repairs Dec 22 RetroArch, buildbot nightlies & v2.4.3..v2.4.6 MIT-host */
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "cfe3b18da3b4593e3ab812a1f3805e9c27a6d749316f975aa0f5de3fa79ac4ab"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "da29cb5ca63a62a5a33d5764b66fb8411a7ac28bfe9fb50b29fa76c6b3a8bfdd"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "20b40c542e9de25ba563f68b7717d65d02bcfbed0a7ed22bb1e8acdbfc63e6e0"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "746b679e678bd103c47043dd22d9bb494d5451b28cbbea4773dbb6339a47297b"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "7328064ca8cc77afc33d76c220b1ad44030bbc1d509c32773f67846662479a93"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "7ff6f52b7e33cb9d5c798b741ad8a332a1b7e2841ed3cd1f13c401397214a6e9"},
    {"664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a",
     "6a44fcc29ea7bedf1851606d8364aa6e42d1dcbf88de87bcb02ecae7785f3560"},
    /* Genesis Plus GX MIT-host repairs Dec 22 RetroArch, MEM1-overflowing nightlies & v2.4.3..v2.4.6 MIT-host */
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "bb5bc943e71a42ea3c8715305b187620a18244a3dd5f0b059cb3e94fe4f7a02b"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "c9562e148c24ba3ec838e3d6ac9160b46dffedd7451484ab0b86d5aa0f8fb5ad"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "2bfa2088fb16b877be2e098f981d6175293938410aa8acba52391bc71d022b73"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "2c3fd78d96d981587b9231f293f41073d7c95d14d741808615b2f343e8f8175a"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "b150d40b4e86b105d6bd1c730ac5813db3b82215cf055bf97a8ce6fbe96f57c2"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "c0135b17173163565f104a7b7da29a9fdb8065c22326650cd223675fd1891764"},
    {"cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086",
     "36fad7302ee2f4569fc3b4882b3348a3127a51b3f8eb3c95ffe8f9f4408a81ed"},
    /* Arcade Netplay MIT-host repairs v2.4.0..v2.5.3 MIT-host builds */
    {"e2e2e451e39a33344644ef09f7f6cb2dd07a53bc9d2a9851a2f31a6aca15b9c4",
     "0ee7ce7fb32ae317ca3d3d39bcb513b0cf5147e1b86dd4ceb7304fdcc12f0bd2"},
    {"e2e2e451e39a33344644ef09f7f6cb2dd07a53bc9d2a9851a2f31a6aca15b9c4",
     "3f78c92eab557b42b2f49e3d3334b8f642ac1f448852c05f6a90f6166834e904"},
    {"e2e2e451e39a33344644ef09f7f6cb2dd07a53bc9d2a9851a2f31a6aca15b9c4",
     "4b4c8e238fad1e562b78f103e1ca8a034e1523213a8ca7d366c254072345fc0e"},
    {"e2e2e451e39a33344644ef09f7f6cb2dd07a53bc9d2a9851a2f31a6aca15b9c4",
     "5fc4a422477fd8c226c56a4a5aed25d3b137f6b8d0c0b8de65e35f42d055e5c0"},
    {"1149eeb5099001351c573a703e5bcbb2f6c2ff95869589720f11a584cc64437a",
     "56140f45ed119afea24ab210821e1dcff9b62e6d138c2ad4f15d4680aa895e7b"},
    {"1149eeb5099001351c573a703e5bcbb2f6c2ff95869589720f11a584cc64437a",
     "ca3561d3b9fe23cd5be0c3cfc584e88a47b96ca501606ceffab5afbc847053bb"},
    {"1149eeb5099001351c573a703e5bcbb2f6c2ff95869589720f11a584cc64437a",
     "220e0517639c3ff454265fd9b96e59678cad33db1d325d7ee4754a063b9f44a1"},
    {"1149eeb5099001351c573a703e5bcbb2f6c2ff95869589720f11a584cc64437a",
     "894743b54ad8bf1ff62a621dc8976086908bba433af4b6bc71dcafe0e810ffb8"},
    {"19e52a1255c772b740fe7dbcd74f14b7ba6fbc9749ac474373e02483453f5c48",
     "cb19b1198e01a62d44a095aef597856c843727924c20c6640c32c547d192fac8"},
    {"19e52a1255c772b740fe7dbcd74f14b7ba6fbc9749ac474373e02483453f5c48",
     "4ffdef20717104542a4d42b895f263a457ce8848d1e4299764ab070e68aedb6f"},
    {"19e52a1255c772b740fe7dbcd74f14b7ba6fbc9749ac474373e02483453f5c48",
     "8346b6a60e919fe2bbf9eebaff4884b7d31526e01b42de96e05a2018cfe65b34"},
    {"19e52a1255c772b740fe7dbcd74f14b7ba6fbc9749ac474373e02483453f5c48",
     "09d6bd76c0dc3483b2b964d3c30e926a0dc0fb936dba10b60d683c82ef18a4ef"},
    {"69757afdc8e26337262fc4823d6f592a6518ebc39f2b3b2bab9bbb3ace044e87",
     "b1752ef89418f9ed939c3b5afc2b06a02a9c80473e941f5df33e067ea12c9688"},
    {"69757afdc8e26337262fc4823d6f592a6518ebc39f2b3b2bab9bbb3ace044e87",
     "238cad1cbe5b172f1387ff07a8615ac00932c1e975f4dd18ac4703fe04b8d07c"},
    {"69757afdc8e26337262fc4823d6f592a6518ebc39f2b3b2bab9bbb3ace044e87",
     "113ec6bfcce515294decc858a0fb95928477d63c60345442eb64bc4020156c81"},
    {"69757afdc8e26337262fc4823d6f592a6518ebc39f2b3b2bab9bbb3ace044e87",
     "c8f1abbf627ec47ad107a4c5b45a15d2cf3c7bb75e1e1c53c28f3838dfcec5ff"},
    {"536adf8dbdca9b52f14c1d5abbf578cef6d8517abbb990be5e7a99572c5dd98b",
     "785f261abd74bb99cba529d371a34c4bbe23422ba797b6d24c60fa5c0108af5e"},
    {"536adf8dbdca9b52f14c1d5abbf578cef6d8517abbb990be5e7a99572c5dd98b",
     "98648cfbd282b524875cbbbface73c13b23e446f9a7ea7bbafc73105e13fbc6a"},
    {"536adf8dbdca9b52f14c1d5abbf578cef6d8517abbb990be5e7a99572c5dd98b",
     "2cdc6c3e001df95b27c0cd36d3ec7fd39370c69a591dc3785df510f6632a5bd7"},
    {"536adf8dbdca9b52f14c1d5abbf578cef6d8517abbb990be5e7a99572c5dd98b",
     "bc57d17dc4d44cb3d566cd37cfe84bd2164acdb8e69859c184c926c8ae54b2f4"},
    /* VBA GX v2.4.5 reset-warning guard repairs v2.4.0..v2.4.4 VBA GX build */
    {"6bd9fc670540f1f1bcb3cf15354702d83b645dde89d2f0ef25f51ae24bbd9940",
     "e9c3988a3284f2f3e33170d32fc532fe66549d99643d01a61ec046a4570ff69a"},
    /* GenPlusGX v2.5.7 VI blackout & XFB init fix repairs v2.4.0..v2.5.6 & legacy builds */
    {"5db291f848a6c13d342e9794387c82c5bc19dbe1c7d3457571e64a3b32cf14a0",
     "43538166a29af163d92652df789e8156929dcd5b9d89b7e9b4ae31aa70c68215"},
    {"5db291f848a6c13d342e9794387c82c5bc19dbe1c7d3457571e64a3b32cf14a0",
     "07626429c0fee2fd40e7d2f06b9d15cda8deebdf74fd32389c012fe80866db69"},
    {"5db291f848a6c13d342e9794387c82c5bc19dbe1c7d3457571e64a3b32cf14a0",
     "c447b22d66f3d3d8002e91e551c89991ed9c3b77c7bd00bafaf01e739dc2197c"},
    /* FCEUGX v2.5.7 Scanline pause label polish repairs v2.4.0..v2.5.6 & legacy builds */
    {"b7056529c81dab6838b7b5ad2e4bc6b24a6af221909eebb03039424478ab67e1",
     "d0246168c61e496c845c1223bf7cdd43fc308c87bc90bb088647bd15b2c17927"},
    {"b7056529c81dab6838b7b5ad2e4bc6b24a6af221909eebb03039424478ab67e1",
     "06348038bb0ade86e2eb383c1fcd217dea864fe8bd39c579e57d58a68f64f3b1"},
    {"b7056529c81dab6838b7b5ad2e4bc6b24a6af221909eebb03039424478ab67e1",
     "1c0fe2448f03bb5624d52b2082a6d1df16eeb8e9c69645417d77780238129ea1"},
    /* Snes9xGX v2.5.7 exact autoload, XFB blackout & pause label fix repairs v2.4.0..v2.5.6 */
    {"58a2572d3eaf3a37df0e402d75fe36de483d797658ff66f109648788d8b91053",
     "7c37a9f010ae256af5aef73647a51f721df8f439f7d0f53a864ff49b79d27156"},
  };
  for (unsigned k = 0; k < sizeof known / sizeof *known; ++k)
    if (!strcmp(e->sha, known[k].target) && !strcmp(digest, known[k].old))
      return known[k].old;
  return NULL;
}

int engine_scan(EngineScan *s, Progress poll) {
  memset(s, 0, sizeof *s);
  int count = 0;
  for (int i = 0; i < ENGINE_COUNT; i++) {
    const Engine *e = engines + i;
    s->peer[i] = -2;
    if (!missing(e->path)) {
      char digest[65];
      int ok = file_digest(e->path, 0, digest, 0, poll);
      if (poll(0))
        return -1;
      if (ok && !strcmp(digest, e->sha))
        continue;
      if (!ok || !(s->legacy[i] = legacy_hash(e, digest))) {
        s->unknown++;
        continue;
      }
    }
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

static const char *commit_temp(const char *tmp, const char *dest,
                               const char *legacy, Progress poll) {
  if (legacy) {
    char digest[65], previous[160];
    snprintf(previous, sizeof previous, "%s.previous", dest);
    if (!file_digest(dest, 0, digest, 0, poll) || poll(0) ||
        strcmp(digest, legacy) || !missing(previous)) {
      unlink(tmp);
      return poll(0) ? "CANCELLED" : "KEPT EXISTING";
    }
    // FatFs cannot replace an occupied path. Keep the old DOL recoverable.
    if (rename(dest, previous)) {
      unlink(tmp);
      return "SD RENAME FAILED";
    }
    if (!missing(dest) || rename(tmp, dest)) {
      unlink(tmp);
      if (!missing(dest) || rename(previous, dest))
        return "CHECK .PREVIOUS";
      return "SD RENAME FAILED";
    }
    return NULL;
  }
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
  const char *legacy = s->legacy[i];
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
  if (!legacy && !missing(e->path))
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
    return commit_temp(tmp, e->path, legacy, poll);
  }

  if (e->buildbot) {
    const char *error = "TRANSFER FAILED";
    for (int attempt = 0; attempt < ENGINE_MAX_RETRIES; attempt++) {
      if (poll(0))
        return "CANCELLED";
      if (!legacy && !missing(e->path))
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
          return commit_temp(dtmp, e->path, legacy, poll);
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
    if (!legacy && !missing(e->path))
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
      return commit_temp(tmp, e->path, legacy, poll);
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
