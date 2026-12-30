/*
 * Scanline Online — Built-in IPS & BPS Soft-Patcher + sd:/patches/nes/ Discovery.
 *
 * ZERO third-party patches or hack catalogs are bundled or prewired.
 * Users supply their own .ips/.bps files in sd:/patches/nes/ (or opt-in
 * receive an ephemeral <= 256 KB host patch in the Waiting Room).
 * Stock ROMs on SD are NEVER modified.
 */
#include "online_patch.h"
#include "online_store.h"
#include <bearssl.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

const char *online_patch_fmt_name(online_patch_fmt_t fmt)
{
    if (fmt == ONLINE_PATCH_FMT_IPS) return "ips";
    if (fmt == ONLINE_PATCH_FMT_BPS) return "bps";
    return "";
}

online_patch_fmt_t online_patch_fmt_from_name(const char *name)
{
    if (!name) return ONLINE_PATCH_FMT_NONE;
    if (!strcasecmp(name, "ips")) return ONLINE_PATCH_FMT_IPS;
    if (!strcasecmp(name, "bps")) return ONLINE_PATCH_FMT_BPS;
    return ONLINE_PATCH_FMT_NONE;
}

uint32_t online_patch_crc32(const uint8_t *data, size_t len)
{
    uLong c = crc32(0L, Z_NULL, 0);
    if (data && len > 0) c = crc32(c, (const Bytef *)data, (uInt)len);
    return (uint32_t)c;
}

static void sha256_buf_hex(const uint8_t *data, size_t len, char out[65])
{
    br_sha256_context ctx;
    br_sha256_init(&ctx);
    if (data && len > 0) br_sha256_update(&ctx, data, len);
    uint8_t digest[32];
    br_sha256_out(&ctx, digest);
    online_hex_encode(digest, 32, out);
}

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool has_ext_ci(const char *name, const char *ext)
{
    const char *dot = strrchr(name, '.');
    return dot && !strcasecmp(dot, ext);
}

/* --------------------- IPS Validation & Application ----------------------- */

static bool validate_ips(const uint8_t *data, size_t len, size_t max_size,
                         online_patch_info_t *info)
{
    if (len < 8 || len > max_size) return false;
    if (memcmp(data, "PATCH", 5) != 0) return false;

    size_t pos = 5;
    size_t max_end = 0;
    bool found_eof = false;

    while (pos + 3 <= len) {
        uint32_t off = ((uint32_t)data[pos] << 16) |
                       ((uint32_t)data[pos + 1] << 8) |
                       (uint32_t)data[pos + 2];
        pos += 3;

        if (off == 0x454f46u) { /* "EOF" */
            size_t rem = len - pos;
            if (rem == 0) {
                found_eof = true;
                break;
            }
            if (rem == 3) {
                uint32_t trunc_sz = ((uint32_t)data[pos] << 16) |
                                    ((uint32_t)data[pos + 1] << 8) |
                                    (uint32_t)data[pos + 2];
                if (trunc_sz > ONLINE_PATCH_MAX_ROM_SIZE) return false;
                pos += 3;
                found_eof = true;
                break;
            }
            return false; /* Trailing garbage */
        }

        if (pos + 2 > len) return false;
        uint32_t rlen = ((uint32_t)data[pos] << 8) | (uint32_t)data[pos + 1];
        pos += 2;

        if (rlen == 0) {
            if (pos + 3 > len) return false;
            uint32_t rle_len = ((uint32_t)data[pos] << 8) | (uint32_t)data[pos + 1];
            pos += 3;
            if (rle_len == 0) return false;
            if ((uint64_t)off + (uint64_t)rle_len > ONLINE_PATCH_MAX_ROM_SIZE) return false;
            if (off + rle_len > max_end) max_end = off + rle_len;
        } else {
            if (pos + rlen > len) return false;
            pos += rlen;
            if ((uint64_t)off + (uint64_t)rlen > ONLINE_PATCH_MAX_ROM_SIZE) return false;
            if (off + rlen > max_end) max_end = off + rlen;
        }
    }

    if (!found_eof || pos != len) return false;

    if (info) {
        memset(info, 0, sizeof *info);
        info->format = ONLINE_PATCH_FMT_IPS;
        info->size = (uint32_t)len;
        info->target_size = (uint32_t)max_end;
        info->has_crc32 = false;
        sha256_buf_hex(data, len, info->sha256);
    }
    return true;
}

static bool apply_ips(const uint8_t *base_rom, size_t base_len,
                      const uint8_t *patch_data, size_t patch_len,
                      size_t max_patch_size,
                      uint8_t **out_buf, size_t *out_len)
{
    online_patch_info_t info;
    if (!validate_ips(patch_data, patch_len, max_patch_size, &info)) return false;
    if (base_len == 0 || base_len > ONLINE_PATCH_MAX_ROM_SIZE) return false;

    size_t final_len = base_len;
    if (info.target_size > final_len) final_len = info.target_size;

    uint8_t *out = calloc(1, final_len);
    if (!out) return false;
    memcpy(out, base_rom, base_len);

    size_t pos = 5;
    while (pos + 3 <= patch_len) {
        uint32_t off = ((uint32_t)patch_data[pos] << 16) |
                       ((uint32_t)patch_data[pos + 1] << 8) |
                       (uint32_t)patch_data[pos + 2];
        pos += 3;

        if (off == 0x454f46u) {
            if (patch_len - pos == 3) {
                uint32_t trunc_sz = ((uint32_t)patch_data[pos] << 16) |
                                    ((uint32_t)patch_data[pos + 1] << 8) |
                                    (uint32_t)patch_data[pos + 2];
                if (trunc_sz <= final_len && trunc_sz > 0)
                    final_len = trunc_sz;
            }
            break;
        }

        uint32_t rlen = ((uint32_t)patch_data[pos] << 8) | (uint32_t)patch_data[pos + 1];
        pos += 2;
        if (rlen == 0) {
            uint32_t rle_len = ((uint32_t)patch_data[pos] << 8) | (uint32_t)patch_data[pos + 1];
            uint8_t fill = patch_data[pos + 2];
            pos += 3;
            memset(out + off, fill, rle_len);
        } else {
            memcpy(out + off, patch_data + pos, rlen);
            pos += rlen;
        }
    }

    *out_buf = out;
    *out_len = final_len;
    return true;
}

/* --------------------- BPS Validation & Application ----------------------- */

static bool bps_read_varint(const uint8_t *data, size_t *pos, size_t limit, uint64_t *val_out)
{
    uint64_t val = 0;
    uint64_t shift = 1;
    for (int i = 0; i < 10; i++) {
        if (*pos >= limit) return false;
        uint8_t x = data[(*pos)++];
        val += (uint64_t)(x & 0x7fu) * shift;
        if (x & 0x80u) {
            *val_out = val;
            return true;
        }
        if (shift > (UINT64_MAX >> 7)) return false;
        shift <<= 7;
        val += shift;
    }
    return false;
}

static bool validate_bps(const uint8_t *data, size_t len, size_t max_size,
                         online_patch_info_t *info)
{
    if (len < 16 || len > max_size) return false;
    if (memcmp(data, "BPS1", 4) != 0) return false;

    size_t footer = len - 12;
    uint32_t src_crc = rd_le32(data + footer);
    uint32_t dst_crc = rd_le32(data + footer + 4);
    uint32_t pat_crc = rd_le32(data + footer + 8);

    if (online_patch_crc32(data, len - 4) != pat_crc) return false;

    size_t pos = 4;
    uint64_t src_size = 0, dst_size = 0, meta_size = 0;
    if (!bps_read_varint(data, &pos, footer, &src_size) ||
        !bps_read_varint(data, &pos, footer, &dst_size) ||
        !bps_read_varint(data, &pos, footer, &meta_size))
        return false;

    if (src_size > ONLINE_PATCH_MAX_ROM_SIZE ||
        dst_size == 0 || dst_size > ONLINE_PATCH_MAX_ROM_SIZE ||
        meta_size > footer - pos)
        return false;
    pos += (size_t)meta_size;

    uint64_t out_off = 0;
    int64_t src_rel = 0, dst_rel = 0;

    while (pos < footer) {
        uint64_t cmd = 0;
        if (!bps_read_varint(data, &pos, footer, &cmd)) return false;
        uint32_t action = (uint32_t)(cmd & 3u);
        uint64_t alen = (cmd >> 2) + 1u;
        if (alen == 0 || out_off + alen > dst_size) return false;

        if (action == 0) { /* SourceRead */
            if (out_off + alen > src_size) return false;
            out_off += alen;
        } else if (action == 1) { /* TargetRead */
            if (alen > footer - pos) return false;
            pos += (size_t)alen;
            out_off += alen;
        } else if (action == 2) { /* SourceCopy */
            uint64_t d = 0;
            if (!bps_read_varint(data, &pos, footer, &d)) return false;
            int64_t delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
            src_rel += delta;
            if (src_rel < 0 || (uint64_t)src_rel + alen > src_size) return false;
            src_rel += (int64_t)alen;
            out_off += alen;
        } else { /* TargetCopy */
            uint64_t d = 0;
            if (!bps_read_varint(data, &pos, footer, &d)) return false;
            int64_t delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
            dst_rel += delta;
            if (dst_rel < 0 || (uint64_t)dst_rel >= out_off ||
                (uint64_t)dst_rel + alen > dst_size)
                return false;
            dst_rel += (int64_t)alen;
            out_off += alen;
        }
    }

    if (pos != footer || out_off != dst_size) return false;

    if (info) {
        memset(info, 0, sizeof *info);
        info->format = ONLINE_PATCH_FMT_BPS;
        info->size = (uint32_t)len;
        info->source_size = (uint32_t)src_size;
        info->target_size = (uint32_t)dst_size;
        info->source_crc32 = src_crc;
        info->target_crc32 = dst_crc;
        info->patch_crc32 = pat_crc;
        info->has_crc32 = true;
        sha256_buf_hex(data, len, info->sha256);
    }
    return true;
}

static bool apply_bps(const uint8_t *base_rom, size_t base_len,
                      const uint8_t *patch_data, size_t patch_len,
                      size_t max_patch_size,
                      uint8_t **out_buf, size_t *out_len)
{
    online_patch_info_t info;
    if (!validate_bps(patch_data, patch_len, max_patch_size, &info)) return false;
    if (base_len != info.source_size) return false;
    if (online_patch_crc32(base_rom, base_len) != info.source_crc32) return false;

    uint8_t *out = calloc(1, info.target_size);
    if (!out) return false;

    size_t footer = patch_len - 12;
    size_t pos = 4;
    uint64_t src_size = 0, dst_size = 0, meta_size = 0;
    bps_read_varint(patch_data, &pos, footer, &src_size);
    bps_read_varint(patch_data, &pos, footer, &dst_size);
    bps_read_varint(patch_data, &pos, footer, &meta_size);
    pos += (size_t)meta_size;

    size_t out_off = 0;
    int64_t src_rel = 0, dst_rel = 0;

    while (pos < footer) {
        uint64_t cmd = 0;
        if (!bps_read_varint(patch_data, &pos, footer, &cmd)) { free(out); return false; }
        uint32_t action = (uint32_t)(cmd & 3u);
        size_t alen = (size_t)((cmd >> 2) + 1u);

        if (action == 0) {
            memcpy(out + out_off, base_rom + out_off, alen);
            out_off += alen;
        } else if (action == 1) {
            memcpy(out + out_off, patch_data + pos, alen);
            pos += alen;
            out_off += alen;
        } else if (action == 2) {
            uint64_t d = 0;
            bps_read_varint(patch_data, &pos, footer, &d);
            int64_t delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
            src_rel += delta;
            memcpy(out + out_off, base_rom + src_rel, alen);
            src_rel += (int64_t)alen;
            out_off += alen;
        } else {
            uint64_t d = 0;
            bps_read_varint(patch_data, &pos, footer, &d);
            int64_t delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
            dst_rel += delta;
            /* TargetCopy may overlap itself (LZ-style), so copy byte-by-byte. */
            for (size_t i = 0; i < alen; i++) {
                out[out_off++] = out[dst_rel++];
            }
        }
    }

    if (out_off != info.target_size ||
        online_patch_crc32(out, info.target_size) != info.target_crc32) {
        free(out);
        return false;
    }

    *out_buf = out;
    *out_len = info.target_size;
    return true;
}

bool online_patch_validate_capped(const uint8_t *data, size_t len, size_t max_size,
                                  online_patch_info_t *info_out)
{
    if (!data || len == 0 || len > max_size) return false;
    if (len >= 5 && memcmp(data, "PATCH", 5) == 0)
        return validate_ips(data, len, max_size, info_out);
    if (len >= 4 && memcmp(data, "BPS1", 4) == 0)
        return validate_bps(data, len, max_size, info_out);
    return false;
}

bool online_patch_validate(const uint8_t *data, size_t len, online_patch_info_t *info_out)
{
    return online_patch_validate_capped(data, len, ONLINE_PATCH_MAX_SIZE, info_out);
}

bool online_patch_validate_offline(const uint8_t *data, size_t len, online_patch_info_t *info_out)
{
    return online_patch_validate_capped(data, len, OFFLINE_PATCH_MAX_SIZE, info_out);
}

bool online_patch_apply_capped(const uint8_t *base_rom, size_t base_len,
                               const uint8_t *patch_data, size_t patch_len,
                               size_t max_patch_size,
                               uint8_t **out_buf, size_t *out_len,
                               char base_sha_out[65],
                               char patch_sha_out[65],
                               char patched_sha_out[65])
{
    if (!base_rom || base_len == 0 || !patch_data || patch_len == 0 || !out_buf || !out_len)
        return false;
    *out_buf = NULL;
    *out_len = 0;

    online_patch_info_t info;
    if (!online_patch_validate_capped(patch_data, patch_len, max_patch_size, &info)) return false;

    bool ok = false;
    if (info.format == ONLINE_PATCH_FMT_IPS)
        ok = apply_ips(base_rom, base_len, patch_data, patch_len, max_patch_size, out_buf, out_len);
    else if (info.format == ONLINE_PATCH_FMT_BPS)
        ok = apply_bps(base_rom, base_len, patch_data, patch_len, max_patch_size, out_buf, out_len);

    if (!ok) return false;

    if (base_sha_out) sha256_buf_hex(base_rom, base_len, base_sha_out);
    if (patch_sha_out) memcpy(patch_sha_out, info.sha256, 65);
    if (patched_sha_out) sha256_buf_hex(*out_buf, *out_len, patched_sha_out);
    return true;
}

bool online_patch_apply(const uint8_t *base_rom, size_t base_len,
                        const uint8_t *patch_data, size_t patch_len,
                        uint8_t **out_buf, size_t *out_len,
                        char base_sha_out[65],
                        char patch_sha_out[65],
                        char patched_sha_out[65])
{
    return online_patch_apply_capped(base_rom, base_len, patch_data, patch_len,
                                     ONLINE_PATCH_MAX_SIZE, out_buf, out_len,
                                     base_sha_out, patch_sha_out, patched_sha_out);
}

bool online_patch_apply_offline(const uint8_t *base_rom, size_t base_len,
                                const uint8_t *patch_data, size_t patch_len,
                                uint8_t **out_buf, size_t *out_len,
                                char base_sha_out[65],
                                char patch_sha_out[65],
                                char patched_sha_out[65])
{
    return online_patch_apply_capped(base_rom, base_len, patch_data, patch_len,
                                     OFFLINE_PATCH_MAX_SIZE, out_buf, out_len,
                                     base_sha_out, patch_sha_out, patched_sha_out);
}

/* --------------------- Read-only ROM & Patch File I/O --------------------- */

static bool ext_allowed_for_core(enum core core, const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return false;
    if (!strcasecmp(dot, ".zip") || !strcasecmp(dot, ".7z")) return false;
    if ((unsigned)core >= CORES || !systems[core].ext) return false;
    size_t n = strlen(dot + 1);
    for (const char *s = systems[core].ext; *s; s++) {
        if (*s == '|' && !strncasecmp(s + 1, dot + 1, n) && s[n + 1] == '|')
            return true;
    }
    return false;
}

static bool read_zip_core_bytes(enum core core, FILE *f, uint8_t **out_buf, size_t *out_len,
                                char ext_out[16])
{
    uint8_t hdr[30];
    while (fread(hdr, 1, 30, f) == 30) {
        if (rd_le32(hdr) != 0x04034b50u) break;
        uint16_t flags  = rd_le16(hdr + 6);
        uint16_t method = rd_le16(hdr + 8);
        uint32_t csize  = rd_le32(hdr + 18);
        uint32_t usize  = rd_le32(hdr + 22);
        uint16_t nlen   = rd_le16(hdr + 26);
        uint16_t elen   = rd_le16(hdr + 28);

        if ((flags & 0x0008u) && csize == 0) return false;
        if (nlen == 0 || nlen >= 256) return false;

        char ename[256];
        if (fread(ename, 1, nlen, f) != nlen) return false;
        ename[nlen] = 0;
        if (elen && fseek(f, elen, SEEK_CUR) != 0) return false;

        bool match = (core == NES)
            ? (has_ext_ci(ename, ".nes") || has_ext_ci(ename, ".unf") ||
               has_ext_ci(ename, ".unif") || has_ext_ci(ename, ".fds"))
            : ext_allowed_for_core(core, ename);
        if (!match) {
            if (fseek(f, (long)csize, SEEK_CUR) != 0) return false;
            continue;
        }
        if (usize == 0 || usize > ONLINE_PATCH_MAX_ROM_SIZE ||
            csize > ONLINE_PATCH_MAX_ROM_SIZE)
            return false;

        const char *edot = strrchr(ename, '.');
        uint8_t *buf = malloc(usize);
        if (!buf) return false;

        if (method == 0) {
            if (csize != usize || fread(buf, 1, usize, f) != usize) {
                free(buf);
                return false;
            }
            *out_buf = buf;
            *out_len = usize;
            if (ext_out && edot) snprintf(ext_out, 16, "%s", edot);
            return true;
        } else if (method == 8) {
            z_stream zs;
            memset(&zs, 0, sizeof zs);
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { free(buf); return false; }
            uint8_t inbuf[4096];
            uint32_t rem = csize;
            zs.next_out = buf;
            zs.avail_out = usize;
            int zrc = Z_OK;
            while (zrc == Z_OK && (rem > 0 || zs.avail_in > 0)) {
                if (zs.avail_in == 0 && rem > 0) {
                    size_t chunk = rem < sizeof inbuf ? rem : sizeof inbuf;
                    if (fread(inbuf, 1, chunk, f) != chunk) {
                        inflateEnd(&zs);
                        free(buf);
                        return false;
                    }
                    zs.next_in = inbuf;
                    zs.avail_in = (uInt)chunk;
                    rem -= (uint32_t)chunk;
                }
                zrc = inflate(&zs, Z_NO_FLUSH);
                if (zrc != Z_OK && zrc != Z_STREAM_END) {
                    inflateEnd(&zs);
                    free(buf);
                    return false;
                }
            }
            size_t got = usize - zs.avail_out;
            inflateEnd(&zs);
            if (zrc != Z_STREAM_END || got == 0) { free(buf); return false; }
            *out_buf = buf;
            *out_len = got;
            if (ext_out && edot) snprintf(ext_out, 16, "%s", edot);
            return true;
        } else {
            free(buf);
            return false;
        }
    }
    return false;
}

bool online_rom_read_bytes_for_core(enum core core, const char *path,
                                    uint8_t **out_buf, size_t *out_len,
                                    char ext_out[16])
{
    if (!path || !*path || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0;
    if (ext_out) ext_out[0] = 0;

    FILE *f = fopen(path, "rb");
    if (!f) return false;

    if (has_ext_ci(path, ".zip")) {
        if (read_zip_core_bytes(core, f, out_buf, out_len, ext_out)) {
            fclose(f);
            return true;
        }
        if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    }

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long fsz = ftell(f);
    if (fsz <= 0 || (uint64_t)fsz > ONLINE_PATCH_MAX_ROM_SIZE) { fclose(f); return false; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }

    uint8_t *buf = malloc((size_t)fsz);
    if (!buf) { fclose(f); return false; }
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);
    *out_buf = buf;
    *out_len = (size_t)fsz;
    if (ext_out) {
        const char *dot = strrchr(path, '.');
        snprintf(ext_out, 16, "%s", dot ? dot : ".bin");
    }
    return true;
}

bool online_snes_has_copier_header(size_t len)
{
    /* Matches SNES9XGX CMemory::HeaderRemove() in memmap.cpp:
     * headerless SNES ROMs are multiples of 0x2000 (8 KB); copier headers add 512 bytes. */
    return len >= (0x2000u + 512u) && (len & 0x1fffu) == 512u;
}

bool online_genesis_has_smd_header(const uint8_t *buf, size_t len)
{
    /* Matches Genesis Plus GX core/loadrom.c:668:
     * 512-byte SMD copier header + interleaved 16 KB (0x4000) blocks. */
    if (!buf || len < (0x4000u + 512u)) return false;
    return memcmp(buf + 0x100, "SEGA", 4) != 0 &&
           ((len / 512u) & 1u) != 0 &&
           (len % 512u) == 0u;
}

void online_genesis_normalize_rom(uint8_t *buf, size_t *len_inout)
{
    if (!buf || !len_inout || *len_inout == 0) return;
    size_t len = *len_inout;

    /* 1. Auto-detect byte-swapped 16-bit dumps (matches GenPlusGX core/loadrom.c:653). */
    bool swapped = false;
    if (len >= 0x110u &&
        (!memcmp(buf + 0x100, "ESAGM GE ARDVI E", 16) ||
         !memcmp(buf + 0x100, "ESAGG NESESI", 12))) {
        swapped = true;
    } else if (len >= 0x80110u &&
               (!memcmp(buf + 0x80100, "ESAGM GE ARDVI E", 16) ||
                !memcmp(buf + 0x80100, "ESAGG NESESI", 12))) {
        swapped = true;
    }
    if (swapped) {
        for (size_t i = 0; i + 1 < len; i += 2) {
            uint8_t tmp = buf[i];
            buf[i] = buf[i + 1];
            buf[i + 1] = tmp;
        }
    }

    /* 2. Auto-detect 512-byte SMD copier header & deinterleave 16 KB blocks (loadrom.c:668). */
    if (online_genesis_has_smd_header(buf, len)) {
        len -= 512u;
        memmove(buf, buf + 512u, len);
        uint8_t *blk = malloc(0x4000u);
        if (blk) {
            size_t blocks = len / 0x4000u;
            for (size_t b = 0; b < blocks; b++) {
                uint8_t *dst = buf + (b * 0x4000u);
                memcpy(blk, dst, 0x4000u);
                for (size_t i = 0; i < 0x2000u; i++) {
                    dst[i * 2u + 0u] = blk[0x2000u + i];
                    dst[i * 2u + 1u] = blk[i];
                }
            }
            free(blk);
        }
    }

    *len_inout = len;
}

bool online_rom_read_canonical_for_core(enum core core, const char *path,
                                        uint8_t **out_buf, size_t *out_len,
                                        char ext_out[16])
{
    if (!online_rom_read_bytes_for_core(core, path, out_buf, out_len, ext_out))
        return false;
    if (core == SNES && online_snes_has_copier_header(*out_len)) {
        memmove(*out_buf, *out_buf + 512, *out_len - 512);
        *out_len -= 512;
    } else if (core == GENESIS) {
        online_genesis_normalize_rom(*out_buf, out_len);
    }
    return true;
}

bool online_rom_read_bytes(const char *path, uint8_t **out_buf, size_t *out_len)
{
    return online_rom_read_bytes_for_core(NES, path, out_buf, out_len, NULL);
}

bool online_patch_read_file_capped(const char *path, size_t max_size,
                                   uint8_t **out_buf, size_t *out_len,
                                   online_patch_info_t *info_out)
{
    if (!path || !*path || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0;

    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (st.st_size <= 0 || (uint64_t)st.st_size > max_size) return false;

    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = malloc(sz);
    if (!buf) { fclose(f); return false; }
    if (fread(buf, 1, sz, f) != sz) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);

    if (!online_patch_validate_capped(buf, sz, max_size, info_out)) {
        free(buf);
        return false;
    }
    *out_buf = buf;
    *out_len = sz;
    return true;
}

bool online_patch_read_file(const char *path, uint8_t **out_buf, size_t *out_len,
                            online_patch_info_t *info_out)
{
    return online_patch_read_file_capped(path, ONLINE_PATCH_MAX_SIZE, out_buf, out_len, info_out);
}

bool online_patch_read_file_offline(const char *path, uint8_t **out_buf, size_t *out_len,
                                    online_patch_info_t *info_out)
{
    return online_patch_read_file_capped(path, OFFLINE_PATCH_MAX_SIZE, out_buf, out_len, info_out);
}

bool online_patch_compute_hashes_for_core(enum core core,
                                          const char *rom_path, const char *patch_path,
                                          char base_sha_out[65],
                                          char patch_sha_out[65],
                                          char patched_sha_out[65],
                                          online_patch_info_t *info_out)
{
    uint8_t *rom_buf = NULL, *patch_buf = NULL, *patched_buf = NULL;
    size_t rom_len = 0, patch_len = 0, patched_len = 0;

    if (!online_rom_read_canonical_for_core(core, rom_path, &rom_buf, &rom_len, NULL)) return false;
    if (!online_patch_read_file(patch_path, &patch_buf, &patch_len, info_out)) {
        free(rom_buf);
        return false;
    }
    bool ok = online_patch_apply(rom_buf, rom_len, patch_buf, patch_len,
                                 &patched_buf, &patched_len,
                                 base_sha_out, patch_sha_out, patched_sha_out);
    free(patched_buf);
    free(patch_buf);
    free(rom_buf);
    return ok;
}

bool online_patch_compute_hashes(const char *rom_path, const char *patch_path,
                                 char base_sha_out[65],
                                 char patch_sha_out[65],
                                 char patched_sha_out[65],
                                 online_patch_info_t *info_out)
{
    return online_patch_compute_hashes_for_core(NES, rom_path, patch_path,
                                                base_sha_out, patch_sha_out,
                                                patched_sha_out, info_out);
}

bool online_patch_sanitize_name(const char *in, char *out, size_t cap)
{
    if (!in || !out || cap < 8) return false;
    /* Reject path separators and traversal outright */
    if (strchr(in, '/') || strchr(in, '\\') || strstr(in, "..")) return false;
    size_t n = 0;
    for (const char *p = in; *p && n + 1 < cap && n < 63; p++) {
        unsigned char c = (unsigned char)*p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' ||
            c == '-' || c == ' ' || c == '(' || c == ')' ||
            c == '[' || c == ']') {
            out[n++] = (char)c;
        } else {
            return false;
        }
    }
    out[n] = 0;
    if (n < 5) return false;
    if (!has_ext_ci(out, ".ips") && !has_ext_ci(out, ".bps")) return false;
    return true;
}

static void ensure_dir_recursive(const char *dir)
{
    struct stat st;
    if (stat(dir, &st) == 0) return;
    char tmp[ROM_PATH];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            if (tmp[0] && tmp[strlen(tmp) - 1] != ':' && stat(tmp, &st) != 0)
                mkdir(tmp, 0777);
            *p = '/';
        }
    }
    if (stat(tmp, &st) != 0) mkdir(tmp, 0777);
}

const char *online_patch_system_slug(enum core core)
{
    switch (core) {
    case NES:      return "nes";
    case FDS:      return "fds";
    case SNES:     return "snes";
    case GB:       return "gb";
    case GBC:      return "gbc";
    case GBA:      return "gba";
    case GENESIS:  return "genesis";
    case GAMEGEAR: return "gamegear";
    case SMS:      return "sms";
    case NGP:      return "ngp";
    case NGPC:     return "ngpc";
    case PCE:      return "pce";
    case SGX:      return "sgx";
    case A2600:    return "a2600";
    case A5200:    return "a5200";
    case A7800:    return "a7800";
    case LYNX:     return "lynx";
    case WSC:      return "wsc";
    case MSX:      return "msx";
    case MSX2:     return "msx2";
    default:       return NULL;
    }
}

bool online_patch_system_dir(enum core core, char *out, size_t cap)
{
    const char *slug = online_patch_system_slug(core);
    if (!slug || !out || cap < 16) return false;
    return snprintf(out, cap, "sd:/patches/%s", slug) < (int)cap;
}

void online_patch_ensure_system_dir(enum core core)
{
    char dir[ROM_PATH];
    if (!online_patch_system_dir(core, dir, sizeof dir)) return;
    ensure_dir_recursive("sd:/patches");
    ensure_dir_recursive(dir);
}

void online_patch_ensure_dirs(void)
{
    ensure_dir_recursive("sd:/patches");
    ensure_dir_recursive(ONLINE_PATCH_DIR);
    ensure_dir_recursive(ONLINE_PATCH_SNES_DIR);
    ensure_dir_recursive(ONLINE_PATCH_GENESIS_DIR);
}

bool online_patch_write_file(const char *path, const uint8_t *data, size_t len)
{
    if (!path || !*path || !data || len == 0 || len > ONLINE_PATCH_MAX_SIZE) return false;
    if (!online_patch_validate(data, len, NULL)) return false;

    const char *slash = strrchr(path, '/');
    if (slash && (size_t)(slash - path) < ROM_PATH) {
        char dir[ROM_PATH];
        memcpy(dir, path, (size_t)(slash - path));
        dir[slash - path] = 0;
        ensure_dir_recursive(dir);
    }

    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t nw = fwrite(data, 1, len, f);
    int rc = fclose(f);
    return nw == len && rc == 0;
}

/* --------------------- sd:/patches/<system>/ Discovery -------------------- */

void online_patch_index_init(online_patch_index_t *idx)
{
    memset(idx, 0, sizeof *idx);
}

void online_patch_index_free(online_patch_index_t *idx)
{
    free(idx->items);
    memset(idx, 0, sizeof *idx);
}

static bool patch_index_add(online_patch_index_t *idx, const char *dir_path,
                            const char *game_folder, const char *name,
                            size_t max_patch_size)
{
    if (idx->count >= ONLINE_MAX_PATCHES) return false;
    char full[ROM_PATH];
    if (snprintf(full, sizeof full, "%s/%s", dir_path, name) >= (int)sizeof full)
        return false;

    uint8_t *buf = NULL;
    size_t len = 0;
    online_patch_info_t info;
    if (!online_patch_read_file_capped(full, max_patch_size, &buf, &len, &info)) return false;
    free(buf);

    if (idx->count == idx->cap) {
        int next_cap = idx->cap ? idx->cap * 2 : 16;
        if (next_cap > ONLINE_MAX_PATCHES) next_cap = ONLINE_MAX_PATCHES;
        online_patch_entry_t *next = realloc(idx->items, (size_t)next_cap * sizeof *next);
        if (!next) return false;
        idx->items = next;
        idx->cap = next_cap;
    }

    online_patch_entry_t *e = &idx->items[idx->count++];
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", full);
    snprintf(e->filename, sizeof e->filename, "%.63s", name);
    snprintf(e->display_name, sizeof e->display_name, "%.63s", name);
    char *dot = strrchr(e->display_name, '.');
    if (dot) *dot = 0;
    if (game_folder && *game_folder)
        snprintf(e->game_folder, sizeof e->game_folder, "%.63s", game_folder);
    e->format = info.format;
    e->size = info.size;
    memcpy(e->sha256, info.sha256, 65);
    e->bps_source_crc32 = info.source_crc32;
    e->bps_has_source_crc = info.has_crc32;
    return true;
}

static int cmp_patch_entry(const void *a, const void *b)
{
    const online_patch_entry_t *pa = (const online_patch_entry_t *)a;
    const online_patch_entry_t *pb = (const online_patch_entry_t *)b;
    int fc = strcasecmp(pa->game_folder, pb->game_folder);
    if (fc != 0) return fc;
    return strcasecmp(pa->filename, pb->filename);
}

int online_patch_index_scan_dir_capped(online_patch_index_t *idx, const char *dir_path,
                                       size_t max_patch_size)
{
    if (!idx || !dir_path || !*dir_path) return 0;
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    int added = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && idx->count < ONLINE_MAX_PATCHES) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        char full[ROM_PATH];
        if (snprintf(full, sizeof full, "%s/%s", dir_path, name) >= (int)sizeof full)
            continue;
#ifdef _DIRENT_HAVE_D_STAT
        const struct stat *stp = &de->d_stat;
#else
        struct stat st;
        if (stat(full, &st) != 0) continue;
        const struct stat *stp = &st;
#endif
        if (S_ISDIR(stp->st_mode)) {
            /* Scan 1-level <GameName>/ subfolder for per-game patches */
            DIR *sub = opendir(full);
            if (!sub) continue;
            struct dirent *sde;
            while ((sde = readdir(sub)) != NULL && idx->count < ONLINE_MAX_PATCHES) {
                const char *sname = sde->d_name;
                if (sname[0] == '.') continue;
                if (!has_ext_ci(sname, ".ips") && !has_ext_ci(sname, ".bps")) continue;
                if (patch_index_add(idx, full, name, sname, max_patch_size)) added++;
            }
            closedir(sub);
        } else if (S_ISREG(stp->st_mode)) {
            if (!has_ext_ci(name, ".ips") && !has_ext_ci(name, ".bps")) continue;
            if (patch_index_add(idx, dir_path, NULL, name, max_patch_size)) added++;
        }
    }
    closedir(d);
    if (idx->count > 1) {
        qsort(idx->items, (size_t)idx->count, sizeof(online_patch_entry_t), cmp_patch_entry);
    }
    return added;
}

int online_patch_index_scan_dir(online_patch_index_t *idx, const char *dir_path)
{
    return online_patch_index_scan_dir_capped(idx, dir_path, ONLINE_PATCH_MAX_SIZE);
}

int online_patch_index_scan_system(online_patch_index_t *idx, enum core core)
{
    if (!idx) return 0;
    char dir[ROM_PATH];
    if (!online_patch_system_dir(core, dir, sizeof dir)) return 0;
    return online_patch_index_scan_dir_capped(idx, dir, OFFLINE_PATCH_MAX_SIZE);
}

int online_patch_index_scan_nes(online_patch_index_t *idx)
{
    if (!idx) return 0;
    online_patch_ensure_dirs();
    return online_patch_index_scan_dir_capped(idx, ONLINE_PATCH_DIR, ONLINE_PATCH_MAX_SIZE);
}

int online_patch_index_scan_snes(online_patch_index_t *idx)
{
    if (!idx) return 0;
    online_patch_ensure_dirs();
    return online_patch_index_scan_dir_capped(idx, ONLINE_PATCH_SNES_DIR, ONLINE_PATCH_MAX_SIZE);
}

int online_patch_index_scan_genesis(online_patch_index_t *idx)
{
    if (!idx) return 0;
    online_patch_ensure_dirs();
    return online_patch_index_scan_dir_capped(idx, ONLINE_PATCH_GENESIS_DIR, ONLINE_PATCH_MAX_SIZE);
}

int online_patch_count_all_systems(void)
{
    int total = 0;
    for (int c = 0; c < CORES; c++) {
        if (!online_patch_system_slug((enum core)c)) continue;
        online_patch_index_t tmp;
        online_patch_index_init(&tmp);
        total += online_patch_index_scan_system(&tmp, (enum core)c);
        online_patch_index_free(&tmp);
    }
    return total;
}

const online_patch_entry_t *online_patch_index_find_sha(const online_patch_index_t *idx,
                                                        const char *sha256_hex)
{
    if (!idx || !sha256_hex || strlen(sha256_hex) != 64) return NULL;
    for (int i = 0; i < idx->count; i++) {
        if (!strcasecmp(idx->items[i].sha256, sha256_hex))
            return &idx->items[i];
    }
    return NULL;
}

/* --------------------- Per-Game Patch Matching & Mod Cache ---------------- */

static void normalize_game_key(const char *in, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!in) return;
    size_t n = 0;
    bool prev_space = true;
    for (const char *p = in; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c)) {
            out[n++] = (char)tolower(c);
            prev_space = false;
        } else if (!prev_space) {
            out[n++] = ' ';
            prev_space = true;
        }
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
}

static bool key_matches_game(const char *cand, const char *k_title,
                             const char *k_disp, const char *k_stem)
{
    if (!cand || !*cand) return false;
    char k1[128], disp[192], k2[128];
    normalize_game_key(cand, k1, sizeof k1);
    if (k1[0]) {
        if ((k_title[0] && !strcmp(k1, k_title)) ||
            (k_disp[0]  && !strcmp(k1, k_disp))  ||
            (k_stem[0]  && !strcmp(k1, k_stem)))
            return true;
    }
    /* Also strip region/rev tags from candidate (e.g. "Super Mario Bros. (World)") */
    char fake_path[220];
    snprintf(fake_path, sizeof fake_path, "%s.rom", cand);
    rom_display_name(disp, sizeof disp, fake_path);
    normalize_game_key(disp, k2, sizeof k2);
    if (k2[0]) {
        if ((k_title[0] && !strcmp(k2, k_title)) ||
            (k_disp[0]  && !strcmp(k2, k_disp))  ||
            (k_stem[0]  && !strcmp(k2, k_stem)))
            return true;
    }
    return false;
}

static void copy_trimmed(const char *src, size_t len, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    while (len > 0 && (*src == ' ' || *src == '\t')) { src++; len--; }
    while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t')) len--;
    if (len >= cap) len = cap - 1;
    memcpy(out, src, len);
    out[len] = 0;
}

online_patch_match_kind_t online_patch_match_game(const online_patch_entry_t *entry,
                                                  const char *game_title,
                                                  const char *rom_path,
                                                  char *mod_name_out,
                                                  size_t mod_name_cap)
{
    if (mod_name_out && mod_name_cap) mod_name_out[0] = 0;
    if (!entry) return ONLINE_PATCH_MATCH_NONE;

    char k_title[128] = {0}, k_disp[128] = {0}, k_stem[128] = {0};
    if (game_title && *game_title) normalize_game_key(game_title, k_title, sizeof k_title);
    if (rom_path && *rom_path) {
        char disp[192];
        rom_display_name(disp, sizeof disp, rom_path);
        normalize_game_key(disp, k_disp, sizeof k_disp);

        const char *base = strrchr(rom_path, '/');
        base = base ? base + 1 : rom_path;
        const char *dot = strrchr(base, '.');
        size_t slen = dot ? (size_t)(dot - base) : strlen(base);
        char stem[192];
        if (slen >= sizeof stem) slen = sizeof stem - 1;
        memcpy(stem, base, slen);
        stem[slen] = 0;
        normalize_game_key(stem, k_stem, sizeof k_stem);
    }

    /* 1. Subfolder pattern: sd:/patches/<system>/<GameName>/<mod>.ips|bps */
    if (entry->game_folder[0]) {
        if (key_matches_game(entry->game_folder, k_title, k_disp, k_stem)) {
            if (mod_name_out && mod_name_cap)
                snprintf(mod_name_out, mod_name_cap, "%s", entry->display_name);
            return ONLINE_PATCH_MATCH_FOLDER;
        }
        return ONLINE_PATCH_MATCH_NONE;
    }

    /* 2. Prefix bracket pattern: sd:/patches/<system>/<GameName> [ModName].ips|bps */
    const char *lb = strchr(entry->display_name, '[');
    const char *rb = lb ? strchr(lb + 1, ']') : NULL;
    if (lb && rb && lb > entry->display_name) {
        char prefix[96];
        copy_trimmed(entry->display_name, (size_t)(lb - entry->display_name),
                     prefix, sizeof prefix);
        if (key_matches_game(prefix, k_title, k_disp, k_stem)) {
            if (mod_name_out && mod_name_cap) {
                copy_trimmed(lb + 1, (size_t)(rb - lb - 1), mod_name_out, mod_name_cap);
                if (!mod_name_out[0])
                    snprintf(mod_name_out, mod_name_cap, "%s", entry->display_name);
            }
            return ONLINE_PATCH_MATCH_PREFIX;
        }
    }

    /* 3. Exact game stem pattern: sd:/patches/<system>/<GameName>.ips|bps */
    if (key_matches_game(entry->display_name, k_title, k_disp, k_stem)) {
        if (mod_name_out && mod_name_cap)
            snprintf(mod_name_out, mod_name_cap, "%s", entry->display_name);
        return ONLINE_PATCH_MATCH_EXACT;
    }

    return ONLINE_PATCH_MATCH_NONE;
}

int online_patch_filter_for_game(const online_patch_index_t *all,
                                 const char *game_title,
                                 const char *rom_path,
                                 int *matched_indices,
                                 int max_out)
{
    if (!all) return 0;
    int count = 0;
    for (int i = 0; i < all->count; i++) {
        if (online_patch_match_game(&all->items[i], game_title, rom_path, NULL, 0) !=
            ONLINE_PATCH_MATCH_NONE) {
            if (matched_indices && count < max_out)
                matched_indices[count] = i;
            count++;
        }
    }
    return count;
}

int online_patch_find_for_rom(enum core core,
                              const char *game_title,
                              const char *rom_path,
                              online_patch_index_t *idx_out,
                              int *matched_indices,
                              int max_out)
{
    if (!online_patch_system_slug(core)) {
        if (idx_out) online_patch_index_init(idx_out);
        return 0;
    }
    online_patch_index_t local;
    online_patch_index_t *idx = idx_out ? idx_out : &local;
    online_patch_index_init(idx);
    online_patch_index_scan_system(idx, core);
    int matched = online_patch_filter_for_game(idx, game_title, rom_path,
                                               matched_indices, max_out);
    if (!idx_out) online_patch_index_free(&local);
    return matched;
}

static void sanitize_cache_stem(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    bool prev_sp = true;
    for (const char *p = in ? in : ""; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '-' || c == '_') {
            out[n++] = (char)c;
            prev_sp = false;
        } else if ((c == ' ' || c == '.') && !prev_sp) {
            out[n++] = ' ';
            prev_sp = true;
        }
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    if (n == 0 && cap > 3) {
        strcpy(out, "mod");
        return;
    }
    out[n] = 0;
}

static void clear_modcache_dir(enum core core, const char *dir_path)
{
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        if (!ext_allowed_for_core(core, name)) continue;
        char full[ROM_PATH];
        if (snprintf(full, sizeof full, "%s/%s", dir_path, name) < (int)sizeof full)
            remove(full);
    }
    closedir(d);
}

bool online_patch_prepare_offline_launch(enum core core,
                                         const char *base_rom_path,
                                         const char *patch_path,
                                         const char *game_title,
                                         const char *mod_label,
                                         command_t *cmd_out,
                                         char cached_rom_out[ROM_PATH],
                                         char base_sha_out[65],
                                         char patch_sha_out[65],
                                         char patched_sha_out[65],
                                         char err_out[64])
{
    if (err_out) err_out[0] = 0;
    if (cached_rom_out) cached_rom_out[0] = 0;
    if (cmd_out) memset(cmd_out, 0, sizeof *cmd_out);

    const char *slug = online_patch_system_slug(core);
    if (!slug || !systems[core].dol || !base_rom_path || !patch_path || !cmd_out) {
        if (err_out) snprintf(err_out, 64, "SYSTEM DOES NOT SUPPORT PATCHING");
        return false;
    }

    uint8_t *base_buf = NULL, *patch_buf = NULL, *patched_buf = NULL;
    size_t base_len = 0, patch_len = 0, patched_len = 0;
    char rom_ext[16] = {0};

    if (!online_rom_read_canonical_for_core(core, base_rom_path, &base_buf, &base_len, rom_ext)) {
        if (err_out) snprintf(err_out, 64, "COULD NOT READ BASE ROM");
        return false;
    }

    online_patch_info_t pinfo;
    if (!online_patch_read_file_offline(patch_path, &patch_buf, &patch_len, &pinfo)) {
        free(base_buf);
        if (err_out) snprintf(err_out, 64, "INVALID OR OVERSIZED PATCH");
        return false;
    }

    bool applied = online_patch_apply_offline(base_buf, base_len, patch_buf, patch_len,
                                              &patched_buf, &patched_len,
                                              base_sha_out, patch_sha_out, patched_sha_out);
    free(base_buf);
    free(patch_buf);
    if (!applied || !patched_buf || patched_len == 0) {
        free(patched_buf);
        if (err_out)
            snprintf(err_out, 64, "%s",
                     pinfo.format == ONLINE_PATCH_FMT_BPS
                         ? "BPS CHECKSUM MISMATCH FOR THIS ROM"
                         : "FAILED TO APPLY PATCH");
        return false;
    }

    char cache_dir[ROM_PATH];
    snprintf(cache_dir, sizeof cache_dir, "%s/%s", ONLINE_MOD_CACHE_ROOT, slug);
    ensure_dir_recursive(ONLINE_MOD_CACHE_ROOT);
    ensure_dir_recursive(cache_dir);
    /* Keep modcache single-file per system so GX substring launch is unambiguous. */
    clear_modcache_dir(core, cache_dir);

    char safe_game[40], safe_mod[32];
    sanitize_cache_stem(game_title && *game_title ? game_title : "game",
                        safe_game, sizeof safe_game);
    sanitize_cache_stem(mod_label && *mod_label ? mod_label : "mod",
                        safe_mod, sizeof safe_mod);
    if (!rom_ext[0] || rom_ext[0] != '.') strcpy(rom_ext, ".bin");
    if (core == GENESIS && !strcasecmp(rom_ext, ".smd")) strcpy(rom_ext, ".md");

    char cache_path[ROM_PATH];
    if (snprintf(cache_path, sizeof cache_path, "%s/%s [%s]%s",
                 cache_dir, safe_game, safe_mod, rom_ext) >= (int)sizeof cache_path) {
        free(patched_buf);
        if (err_out) snprintf(err_out, 64, "MOD CACHE PATH TOO LONG");
        return false;
    }

    FILE *f = fopen(cache_path, "wb");
    if (!f) {
        free(patched_buf);
        if (err_out) snprintf(err_out, 64, "CANNOT WRITE MOD CACHE TO SD");
        return false;
    }
    size_t nw = fwrite(patched_buf, 1, patched_len, f);
    int rc = fclose(f);
    free(patched_buf);
    if (nw != patched_len || rc != 0) {
        remove(cache_path);
        if (err_out) snprintf(err_out, 64, "MOD CACHE WRITE FAILED");
        return false;
    }

    /* Ensure offline modded launch never inherits a stale netplay.cfg. */
    if (core == NES || core == FDS || core == SNES || core == GENESIS) {
        remove(ONLINE_HANDOFF_FILE);
    }

    if (!game_command(cmd_out, core, cache_path)) {
        if (err_out) snprintf(err_out, 64, "INVALID EMULATOR COMMAND");
        return false;
    }
    if (cached_rom_out) snprintf(cached_rom_out, ROM_PATH, "%s", cache_path);
    return true;
}
