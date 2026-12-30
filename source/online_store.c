#include "online_store.h"
#include "ed25519.h"
#include "online_patch.h"
#include <bearssl.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <zlib.h>

#ifdef HW_RVL
#include <ogc/lwp_watchdog.h>
#include <ogc/system.h>
#include <unistd.h>
#endif

static const char *const COLOR_NAMES[ONLINE_COLOR_COUNT] = {
    "gold", "green", "blue", "red", "purple", "cyan", "orange", "pink"
};

static const char *const ICON_NAMES[ONLINE_ICON_COUNT] = {
    "crt", "pad", "cart", "star", "bolt", "crown"
};

static const char *const ICON_LABELS[ONLINE_ICON_COUNT] = {
    "CRT", "PAD", "CART", "STAR", "BOLT", "CROWN"
};

static const char *const REGION_CODES[ONLINE_REGION_COUNT] = {
    "US-E", "US-W", "EU", "JP", "OTHER"
};

static const char *const REGION_LABELS[ONLINE_REGION_COUNT] = {
    "US-EAST", "US-WEST", "EUROPE", "JAPAN", "OTHER"
};

const char *online_color_name(int idx)
{
    if (idx < 0 || idx >= ONLINE_COLOR_COUNT) return COLOR_NAMES[0];
    return COLOR_NAMES[idx];
}

int online_color_from_name(const char *name)
{
    if (!name) return 0;
    for (int i = 0; i < ONLINE_COLOR_COUNT; i++)
        if (!strcasecmp(name, COLOR_NAMES[i])) return i;
    return 0;
}

const char *online_icon_name(int idx)
{
    if (idx < 0 || idx >= ONLINE_ICON_COUNT) return ICON_NAMES[0];
    return ICON_NAMES[idx];
}

const char *online_icon_label(int idx)
{
    if (idx < 0 || idx >= ONLINE_ICON_COUNT) return ICON_LABELS[0];
    return ICON_LABELS[idx];
}

int online_icon_from_name(const char *name)
{
    if (!name) return 0;
    for (int i = 0; i < ONLINE_ICON_COUNT; i++)
        if (!strcasecmp(name, ICON_NAMES[i])) return i;
    return 0;
}

const char *online_region_code(int idx)
{
    if (idx < 0 || idx >= ONLINE_REGION_COUNT) return REGION_CODES[0];
    return REGION_CODES[idx];
}

const char *online_region_label(int idx)
{
    if (idx < 0 || idx >= ONLINE_REGION_COUNT) return REGION_LABELS[0];
    return REGION_LABELS[idx];
}

int online_region_from_code(const char *code)
{
    if (!code) return 0;
    for (int i = 0; i < ONLINE_REGION_COUNT; i++) {
        if (!strcasecmp(code, REGION_CODES[i]) || !strcasecmp(code, REGION_LABELS[i]))
            return i;
    }
    return 0;
}

void online_hex_encode(const uint8_t *in, size_t len, char *out)
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2]     = hex[in[i] >> 4];
        out[i * 2 + 1] = hex[in[i] & 0x0f];
    }
    out[len * 2] = 0;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool online_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_len)
{
    if (!hex || hex_len != out_len * 2) return false;
    for (size_t i = 0; i < out_len; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void gather_entropy(uint8_t out[32])
{
    br_sha512_context ctx;
    br_sha512_init(&ctx);

    time_t t = time(NULL);
    br_sha512_update(&ctx, &t, sizeof t);

#ifdef HW_RVL
    uint32_t rev = SYS_GetHollywoodRevision();
    br_sha512_update(&ctx, &rev, sizeof rev);
    for (int i = 0; i < 64; i++) {
        uint64_t tick = gettime();
        br_sha512_update(&ctx, &tick, sizeof tick);
        usleep(250);
    }
#else
    FILE *ur = fopen("/dev/urandom", "rb");
    if (ur) {
        uint8_t buf[64];
        size_t n = fread(buf, 1, sizeof buf, ur);
        fclose(ur);
        if (n > 0) br_sha512_update(&ctx, buf, n);
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    br_sha512_update(&ctx, &ts, sizeof ts);
    uintptr_t addr = (uintptr_t)&ctx;
    br_sha512_update(&ctx, &addr, sizeof addr);
#endif
    uint8_t digest[64];
    br_sha512_out(&ctx, digest);
    memcpy(out, digest, 32);
    memset(digest, 0, sizeof digest);
}

static const uint8_t KEY_MAGIC[4] = { 'S', 'L', 'K', '1' };

static void ensure_parent_dir(const char *file_path)
{
    char dir[ROM_PATH];
    const char *slash = strrchr(file_path, '/');
    if (!slash || (size_t)(slash - file_path) >= sizeof dir) return;
    memcpy(dir, file_path, (size_t)(slash - file_path));
    dir[slash - file_path] = 0;
    struct stat st;
    if (stat(dir, &st) != 0) mkdir(dir, 0777);
}

bool online_identity_save(const online_identity_t *id, const char *key_path)
{
    if (!id || !key_path || !*key_path) return false;
    ensure_parent_dir(key_path);
    uint8_t blob[68];
    memcpy(blob, KEY_MAGIC, 4);
    memcpy(blob + 4, id->seed, 32);
    memcpy(blob + 36, id->pub, 32);

    FILE *f = fopen(key_path, "wb");
    if (!f) return false;
    size_t nw = fwrite(blob, 1, sizeof blob, f);
    int rc = fclose(f);
    memset(blob, 0, sizeof blob);
    return nw == sizeof blob && rc == 0;
}

bool online_identity_load_or_create(online_identity_t *id, const char *key_path,
                                    const uint8_t *opt_seed)
{
    if (!id) return false;
    memset(id, 0, sizeof *id);

    if (key_path && *key_path && !opt_seed) {
        FILE *f = fopen(key_path, "rb");
        if (f) {
            uint8_t blob[68];
            size_t nr = fread(blob, 1, sizeof blob, f);
            fclose(f);
            if (nr == sizeof blob && !memcmp(blob, KEY_MAGIC, 4)) {
                memcpy(id->seed, blob + 4, 32);
                ed25519_public_key(id->pub, id->seed);
                /* Verify stored pubkey matches derived pubkey. */
                if (!memcmp(id->pub, blob + 36, 32)) {
                    online_hex_encode(id->pub, 32, id->pub_hex);
                    id->key_loaded = true;
                    id->key_on_sd = true;
                    memset(blob, 0, sizeof blob);
                    return true;
                }
            }
            memset(blob, 0, sizeof blob);
        }
    }

    if (opt_seed) memcpy(id->seed, opt_seed, 32);
    else gather_entropy(id->seed);

    ed25519_public_key(id->pub, id->seed);
    online_hex_encode(id->pub, 32, id->pub_hex);
    id->key_loaded = true;
    id->key_on_sd = (key_path && *key_path) ? online_identity_save(id, key_path) : false;
    return true;
}

void online_profile_defaults(online_profile_t *p)
{
    memset(p, 0, sizeof *p);
    strcpy(p->tag, "PLAYER");
    strcpy(p->discriminator, "0000");
    online_profile_rebuild_handle(p);
    p->color = ONLINE_COLOR_GOLD;
    p->icon = ONLINE_ICON_CRT;
    p->region = ONLINE_REGION_USE;
    p->profile_set = false;
    snprintf(p->server_url, sizeof p->server_url, "%s", ONLINE_DEFAULT_URL);
}

void online_profile_rebuild_handle(online_profile_t *p)
{
    if (!p->tag[0]) strcpy(p->tag, "PLAYER");
    if (p->discriminator[0])
        snprintf(p->handle, sizeof p->handle, "%s#%s", p->tag, p->discriminator);
    else
        snprintf(p->handle, sizeof p->handle, "%s", p->tag);
}

static void trim_ws(char *s)
{
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void sanitize_tag(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; src && *src && n + 1 < cap && n < ONLINE_TAG_MAX; src++) {
        unsigned char c = (unsigned char)toupper((unsigned char)*src);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
            dst[n++] = (char)c;
    }
    dst[n] = 0;
}

bool online_profile_load(online_profile_t *p, const char *cfg_path)
{
    online_profile_defaults(p);
    if (!cfg_path || !*cfg_path) return false;
    FILE *f = fopen(cfg_path, "rb");
    if (!f) return false;
    char line[320];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        trim_ws(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq++ = 0;
        trim_ws(line);
        trim_ws(eq);
        if (!strcmp(line, "tag")) {
            char clean[16];
            sanitize_tag(clean, sizeof clean, eq);
            if (strlen(clean) >= ONLINE_TAG_MIN) strcpy(p->tag, clean);
        } else if (!strcmp(line, "discriminator")) {
            if (strlen(eq) == 4 && isdigit((unsigned char)eq[0]) && isdigit((unsigned char)eq[1]) &&
                isdigit((unsigned char)eq[2]) && isdigit((unsigned char)eq[3]))
                snprintf(p->discriminator, sizeof p->discriminator, "%s", eq);
        } else if (!strcmp(line, "player_id")) {
            if (strlen(eq) <= 16) snprintf(p->player_id, sizeof p->player_id, "%s", eq);
        } else if (!strcmp(line, "color")) {
            p->color = online_color_from_name(eq);
        } else if (!strcmp(line, "icon")) {
            p->icon = online_icon_from_name(eq);
        } else if (!strcmp(line, "region")) {
            p->region = online_region_from_code(eq);
        } else if (!strcmp(line, "profile_set")) {
            p->profile_set = (eq[0] == '1' || !strcasecmp(eq, "true"));
        } else if (!strcmp(line, "server_url")) {
            if ((!strncmp(eq, "http://", 7) || !strncmp(eq, "https://", 8)) &&
                strlen(eq) < sizeof p->server_url && !strpbrk(eq, "\r\n\t ")) {
                snprintf(p->server_url, sizeof p->server_url, "%s", eq);
            }
        }
    }
    fclose(f);
    online_profile_rebuild_handle(p);
    return true;
}

bool online_profile_save(const online_profile_t *p, const char *cfg_path)
{
    if (!p || !cfg_path || !*cfg_path) return false;
    ensure_parent_dir(cfg_path);
    FILE *f = fopen(cfg_path, "wb");
    if (!f) return false;
    int ok = fprintf(f,
        "# Scanline Online profile & relay config (no passwords stored)\n"
        "tag = %s\n"
        "discriminator = %s\n"
        "player_id = %s\n"
        "color = %s\n"
        "icon = %s\n"
        "region = %s\n"
        "profile_set = %d\n"
        "server_url = %s\n",
        p->tag, p->discriminator, p->player_id,
        online_color_name(p->color),
        online_icon_name(p->icon),
        online_region_code(p->region),
        p->profile_set ? 1 : 0,
        p->server_url[0] ? p->server_url : ONLINE_DEFAULT_URL) > 0;
    return fclose(f) == 0 && ok;
}

bool online_social_load(online_social_cache_t *sc, const char *path)
{
    memset(sc, 0, sizeof *sc);
    if (!path || !*path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        if (!strncmp(line, "friend\t", 7) && sc->friend_count < ONLINE_MAX_SOCIAL) {
            online_friend_t *fr = &sc->friends[sc->friend_count];
            memset(fr, 0, sizeof *fr);
            char col[16] = "gold", ico[16] = "crt", reg[16] = "US-E";
            if (sscanf(line + 7, "%19[^\t]\t%23[^\t]\t%15[^\t]\t%15[^\t]\t%15[^\t]",
                       fr->player_id, fr->handle, col, ico, reg) >= 2) {
                fr->color = online_color_from_name(col);
                fr->icon = online_icon_from_name(ico);
                fr->region = online_region_from_code(reg);
                strcpy(fr->status, "offline");
                const char *hash = strchr(fr->handle, '#');
                if (hash && (size_t)(hash - fr->handle) < sizeof fr->tag) {
                    memcpy(fr->tag, fr->handle, (size_t)(hash - fr->handle));
                    fr->tag[hash - fr->handle] = 0;
                    size_t dlen = strlen(hash + 1);
                    if (dlen >= sizeof fr->discriminator) dlen = sizeof fr->discriminator - 1;
                    memcpy(fr->discriminator, hash + 1, dlen);
                    fr->discriminator[dlen] = 0;
                } else {
                    size_t hlen = strlen(fr->handle);
                    if (hlen >= sizeof fr->tag) hlen = sizeof fr->tag - 1;
                    memcpy(fr->tag, fr->handle, hlen);
                    fr->tag[hlen] = 0;
                }
                sc->friend_count++;
            }
        } else if (!strncmp(line, "block\t", 6) && sc->block_count < ONLINE_MAX_SOCIAL) {
            online_block_t *bl = &sc->blocks[sc->block_count];
            memset(bl, 0, sizeof *bl);
            if (sscanf(line + 6, "%19[^\t]\t%23[^\t]", bl->player_id, bl->handle) == 2) {
                const char *hash = strchr(bl->handle, '#');
                if (hash && (size_t)(hash - bl->handle) < sizeof bl->tag) {
                    memcpy(bl->tag, bl->handle, (size_t)(hash - bl->handle));
                    bl->tag[hash - bl->handle] = 0;
                    size_t dlen = strlen(hash + 1);
                    if (dlen >= sizeof bl->discriminator) dlen = sizeof bl->discriminator - 1;
                    memcpy(bl->discriminator, hash + 1, dlen);
                    bl->discriminator[dlen] = 0;
                } else {
                    size_t hlen = strlen(bl->handle);
                    if (hlen >= sizeof bl->tag) hlen = sizeof bl->tag - 1;
                    memcpy(bl->tag, bl->handle, hlen);
                    bl->tag[hlen] = 0;
                }
                sc->block_count++;
            }
        }
    }
    fclose(f);
    return true;
}

bool online_social_save(const online_social_cache_t *sc, const char *path)
{
    if (!sc || !path || !*path) return false;
    ensure_parent_dir(path);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "# Scanline Online cached friends & blocks\n");
    for (int i = 0; i < sc->friend_count; i++) {
        const online_friend_t *fr = &sc->friends[i];
        fprintf(f, "friend\t%s\t%s\t%s\t%s\t%s\n",
                fr->player_id, fr->handle,
                online_color_name(fr->color),
                online_icon_name(fr->icon),
                online_region_code(fr->region));
    }
    for (int i = 0; i < sc->block_count; i++) {
        const online_block_t *bl = &sc->blocks[i];
        fprintf(f, "block\t%s\t%s\n", bl->player_id, bl->handle);
    }
    return fclose(f) == 0;
}

/* ------------------ NES ROM SHA-256 hashing (.nes & .zip) ------------------ */

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool has_ext_ci(const char *name, const char *ext)
{
    const char *dot = strrchr(name, '.');
    return dot && !strcasecmp(dot, ext);
}

static bool is_zip_entry_for_core(enum core core, const char *ename)
{
    if (core == SNES) {
        return has_ext_ci(ename, ".sfc") || has_ext_ci(ename, ".smc") ||
               has_ext_ci(ename, ".fig") || has_ext_ci(ename, ".swc");
    }
    return has_ext_ci(ename, ".nes") || has_ext_ci(ename, ".unf") ||
           has_ext_ci(ename, ".unif") || has_ext_ci(ename, ".fds");
}

static bool hash_zip_core_entry(enum core core, FILE *f, uint8_t digest[32], uint32_t *size_out)
{
    uint8_t hdr[30];
    while (fread(hdr, 1, 30, f) == 30) {
        if (le32(hdr) != 0x04034b50u) break;
        uint16_t flags  = le16(hdr + 6);
        uint16_t method = le16(hdr + 8);
        uint32_t csize  = le32(hdr + 18);
        uint32_t usize  = le32(hdr + 22);
        uint16_t nlen   = le16(hdr + 26);
        uint16_t elen   = le16(hdr + 28);

        /* Data descriptor flag without local sizes is rare; fall back cleanly. */
        if ((flags & 0x0008u) && csize == 0) return false;
        if (nlen == 0 || nlen >= 256) return false;

        char ename[256];
        if (fread(ename, 1, nlen, f) != nlen) return false;
        ename[nlen] = 0;
        if (elen && fseek(f, elen, SEEK_CUR) != 0) return false;

        if (!is_zip_entry_for_core(core, ename)) {
            if (fseek(f, (long)csize, SEEK_CUR) != 0) return false;
            continue;
        }
        /* Reject absurdly large ROM dumps (> 8 MB). */
        if (usize > 8u * 1024u * 1024u || csize > 8u * 1024u * 1024u) return false;

        /* Strip optional 512-byte SMC/SWC/FIG copier header for SNES so .sfc/.smc/.zip match. */
        size_t skip_rem = (core == SNES && online_snes_has_copier_header(usize)) ? 512u : 0u;

        br_sha256_context ctx;
        br_sha256_init(&ctx);
        uint32_t total = 0;

        if (method == 0) {
            /* Stored uncompressed */
            uint8_t buf[4096];
            uint32_t rem = csize;
            while (rem > 0) {
                size_t chunk = rem < sizeof buf ? rem : sizeof buf;
                if (fread(buf, 1, chunk, f) != chunk) return false;
                size_t off = 0;
                if (skip_rem > 0) {
                    off = chunk < skip_rem ? chunk : skip_rem;
                    skip_rem -= off;
                }
                if (chunk > off) {
                    br_sha256_update(&ctx, buf + off, chunk - off);
                    total += (uint32_t)(chunk - off);
                }
                rem -= (uint32_t)chunk;
            }
        } else if (method == 8) {
            /* Raw DEFLATE */
            z_stream zs;
            memset(&zs, 0, sizeof zs);
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
            uint8_t inbuf[4096], outbuf[4096];
            uint32_t rem = csize;
            int zrc = Z_OK;
            while (zrc == Z_OK && (rem > 0 || zs.avail_in > 0)) {
                if (zs.avail_in == 0 && rem > 0) {
                    size_t chunk = rem < sizeof inbuf ? rem : sizeof inbuf;
                    if (fread(inbuf, 1, chunk, f) != chunk) {
                        inflateEnd(&zs);
                        return false;
                    }
                    zs.next_in = inbuf;
                    zs.avail_in = (uInt)chunk;
                    rem -= (uint32_t)chunk;
                }
                zs.next_out = outbuf;
                zs.avail_out = sizeof outbuf;
                zrc = inflate(&zs, Z_NO_FLUSH);
                if (zrc != Z_OK && zrc != Z_STREAM_END) {
                    inflateEnd(&zs);
                    return false;
                }
                size_t produced = sizeof outbuf - zs.avail_out;
                if (produced > 0) {
                    size_t off = 0;
                    if (skip_rem > 0) {
                        off = produced < skip_rem ? produced : skip_rem;
                        skip_rem -= off;
                    }
                    if (produced > off) {
                        br_sha256_update(&ctx, outbuf + off, produced - off);
                        total += (uint32_t)(produced - off);
                    }
                    if (total > 8u * 1024u * 1024u) {
                        inflateEnd(&zs);
                        return false;
                    }
                }
            }
            inflateEnd(&zs);
            if (zrc != Z_STREAM_END) return false;
        } else {
            return false;
        }

        br_sha256_out(&ctx, digest);
        if (size_out) *size_out = total;
        return true;
    }
    return false;
}

/* Strictly our 5 wired-in Arcade engines across 9 Horizontal + TATE DOL slots
 * (matching source/launch.c lines 102-112 verbatim; Neo Geo is Horizontal-only). */
#define ONLINE_ARCADE_APP "sd:/apps/retroarch-arcade/"
#define ONLINE_TATE_APP   "sd:/apps/retroarch-arcade-tate/"
static const struct {
    const char *folder;
    const char *engine;
    const char *dol_horiz;
    const char *dol_tate;
} ONLINE_ARCADE_SLOTS[] = {
    { "cps1",    "fbalpha2012_cps1",   ONLINE_ARCADE_APP "fbalpha2012_cps1_libretro_wii.dol",   ONLINE_TATE_APP "fbalpha2012_cps1_libretro_wii.dol" },
    { "cps2",    "fbalpha2012_cps2",   ONLINE_ARCADE_APP "fbalpha2012_cps2_libretro_wii.dol",   ONLINE_TATE_APP "fbalpha2012_cps2_libretro_wii.dol" },
    { "neogeo",  "fbalpha2012_neogeo", ONLINE_ARCADE_APP "fbalpha2012_neogeo_libretro_wii.dol", NULL },
    { "classic", "fbalpha2012",        ONLINE_ARCADE_APP "fbalpha2012_libretro_wii.dol",        ONLINE_TATE_APP "fbalpha2012_libretro_wii.dol" },
    { "mame",    "mame2003_plus",      ONLINE_ARCADE_APP "mame2003_plus_libretro_wii.dol",      ONLINE_TATE_APP "mame2003_plus_libretro_wii.dol" },
};
#define ONLINE_ARCADE_SLOT_COUNT (sizeof(ONLINE_ARCADE_SLOTS) / sizeof(ONLINE_ARCADE_SLOTS[0]))

bool online_is_arcade_bios_zip(const char *name)
{
    if (!name || !*name) return true;
    const char *slash = strrchr(name, '/');
    const char *base = slash ? slash + 1 : name;
    static const char *const bios[] = {
        "neogeo.zip", "qsound.zip", "qsound_hle.zip", "namco51.zip", "namco54.zip"
    };
    for (size_t i = 0; i < sizeof(bios) / sizeof(bios[0]); i++) {
        if (!strcasecmp(base, bios[i])) return true;
    }
    return false;
}

static bool is_valid_arcade_game_zip(const char *name)
{
    if (!name || !*name || online_is_arcade_bios_zip(name)) return false;
    size_t n = strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
    return n > 0 && n <= 64 && !strcasecmp(name + n, ".zip");
}

const char *online_arcade_engine_for_path(enum core core, const char *path)
{
    if (!path || (core != ARCADE && core != ARCADE_TATE)) return NULL;
    const char *slash = strrchr(path, '/');
    if (!slash || !is_valid_arcade_game_zip(slash + 1)) return NULL;
    size_t dir_len = (size_t)(slash - path);
    if (dir_len >= ROM_PATH) return NULL;
    char dir[ROM_PATH];
    memcpy(dir, path, dir_len);
    dir[dir_len] = 0;

    const char *root = systems[core].root;
    if (!root) return NULL;
    for (size_t i = 0; i < ONLINE_ARCADE_SLOT_COUNT; i++) {
        if (core == ARCADE_TATE && !ONLINE_ARCADE_SLOTS[i].dol_tate) continue;
        char expected[ROM_PATH];
        snprintf(expected, sizeof expected, "%s/%s", root, ONLINE_ARCADE_SLOTS[i].folder);
        if (!strcmp(dir, expected)) return ONLINE_ARCADE_SLOTS[i].engine;
    }
    return NULL;
}

const char *online_arcade_dol_for_engine(const char *system, const char *engine)
{
    if (!system || !engine) return NULL;
    bool is_tate = !strcasecmp(system, "tate");
    bool is_arc  = !strcasecmp(system, "arcade");
    if (!is_tate && !is_arc) return NULL;
    for (size_t i = 0; i < ONLINE_ARCADE_SLOT_COUNT; i++) {
        if (!strcasecmp(engine, ONLINE_ARCADE_SLOTS[i].engine)) {
            return is_tate ? ONLINE_ARCADE_SLOTS[i].dol_tate
                           : ONLINE_ARCADE_SLOTS[i].dol_horiz;
        }
    }
    return NULL;
}

const char *online_engine_short_label(const char *engine)
{
    if (!engine || !*engine) return "FCEUGX";
    if (!strcasecmp(engine, "fbalpha2012_cps1"))   return "CPS1";
    if (!strcasecmp(engine, "fbalpha2012_cps2"))   return "CPS2";
    if (!strcasecmp(engine, "fbalpha2012_neogeo")) return "NEOGEO";
    if (!strcasecmp(engine, "fbalpha2012"))        return "FBA2012";
    if (!strcasecmp(engine, "mame2003_plus"))      return "MAME03+";
    if (!strcasecmp(engine, "genplus-gx"))         return "GENPLUS-GX";
    if (!strcasecmp(engine, "snes9xgx"))           return "SNES9XGX";
    return "FCEUGX";
}

bool online_rom_hash_file_for_core(enum core core, const char *path,
                                   char sha256_out[65], uint32_t *size_out)
{
    if (!path || !*path || !sha256_out) return false;

    /* Genesis canonical SHA-256 strips 512B SMD headers, deinterleaves 16 KB blocks,
     * and normalizes byte-swapped dumps (matching Genesis Plus GX core/loadrom.c). */
    if (core == GENESIS) {
        uint8_t *buf = NULL;
        size_t len = 0;
        if (!online_rom_read_canonical_for_core(GENESIS, path, &buf, &len, NULL) ||
            !buf || len == 0) {
            free(buf);
            return false;
        }
        uint8_t digest[32];
        br_sha256_context ctx;
        br_sha256_init(&ctx);
        br_sha256_update(&ctx, buf, len);
        br_sha256_out(&ctx, digest);
        free(buf);
        online_hex_encode(digest, 32, sha256_out);
        if (size_out) *size_out = (uint32_t)len;
        return true;
    }

    FILE *f = fopen(path, "rb");
    if (!f) return false;

    uint8_t digest[32];
    uint32_t total = 0;

    /* Arcade & TATE canonical SHA-256 hashes the complete game .zip archive directly
     * (never extracting inner entries; supports large Neo Geo / CPS2 ROM zips). */
    if (core == ARCADE || core == ARCADE_TATE) {
        br_sha256_context ctx;
        br_sha256_init(&ctx);
        uint8_t buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
            br_sha256_update(&ctx, buf, n);
            total += (uint32_t)n;
            if (total > 128u * 1024u * 1024u) { fclose(f); return false; }
        }
        int err = ferror(f);
        fclose(f);
        if (err || total == 0) return false;
        br_sha256_out(&ctx, digest);
        online_hex_encode(digest, 32, sha256_out);
        if (size_out) *size_out = total;
        return true;
    }

    if (has_ext_ci(path, ".zip")) {
        if (hash_zip_core_entry(core, f, digest, &total)) {
            fclose(f);
            online_hex_encode(digest, 32, sha256_out);
            if (size_out) *size_out = total;
            return true;
        }
        /* Fall back to hashing raw file bytes if zip parse failed. */
        if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    }

    if (core == SNES) {
        if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
        long fsz = ftell(f);
        if (fsz <= 0 || (uint64_t)fsz > 8u * 1024u * 1024u) { fclose(f); return false; }
        long start_off = online_snes_has_copier_header((size_t)fsz) ? 512L : 0L;
        if (fseek(f, start_off, SEEK_SET) != 0) { fclose(f); return false; }
    }

    br_sha256_context ctx;
    br_sha256_init(&ctx);
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        br_sha256_update(&ctx, buf, n);
        total += (uint32_t)n;
        if (total > 8u * 1024u * 1024u) { fclose(f); return false; }
    }
    int err = ferror(f);
    fclose(f);
    if (err || total == 0) return false;

    br_sha256_out(&ctx, digest);
    online_hex_encode(digest, 32, sha256_out);
    if (size_out) *size_out = total;
    return true;
}

bool online_rom_hash_file(const char *path, char sha256_out[65], uint32_t *size_out)
{
    return online_rom_hash_file_for_core(NES, path, sha256_out, size_out);
}

static uint32_t fnv1a_path(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 16777619u;
    }
    return h;
}

static bool rom_index_rehash(online_rom_index_t *idx, int min_cap)
{
    int cap = idx->bucket_cap ? idx->bucket_cap : 128;
    while (cap < min_cap) cap *= 2;
    int *nb = calloc((size_t)cap, sizeof *nb);
    if (!nb) return false;
    int mask = cap - 1;
    for (int i = 0; i < idx->count; i++) {
        uint32_t slot = fnv1a_path(idx->items[i].path) & (uint32_t)mask;
        while (nb[slot] != 0) slot = (slot + 1u) & (uint32_t)mask;
        nb[slot] = i + 1;
    }
    free(idx->buckets);
    idx->buckets = nb;
    idx->bucket_cap = cap;
    return true;
}

static int rom_index_find_path(online_rom_index_t *idx, const char *path)
{
    if (!idx || !path || idx->count <= 0) return -1;
    if (!idx->buckets) {
        if (!rom_index_rehash(idx, idx->count * 2 + 64)) {
            for (int i = 0; i < idx->count; i++) {
                if (!strcmp(idx->items[i].path, path)) return i;
            }
            return -1;
        }
    }
    int mask = idx->bucket_cap - 1;
    uint32_t slot = fnv1a_path(path) & (uint32_t)mask;
    while (idx->buckets[slot] != 0) {
        int pos = idx->buckets[slot] - 1;
        if (pos >= 0 && pos < idx->count && !strcmp(idx->items[pos].path, path))
            return pos;
        slot = (slot + 1u) & (uint32_t)mask;
    }
    return -1;
}

static const char *engine_for_core_and_path(enum core core, const char *path)
{
    if (core == ARCADE || core == ARCADE_TATE)
        return online_arcade_engine_for_path(core, path);
    if (core == GENESIS) return "genplus-gx";
    if (core == SNES) return "snes9xgx";
    return "fceugx";
}

enum core online_infer_core_from_path(const char *path)
{
    if (!path || !*path) return NES;
    if (systems[ARCADE_TATE].root &&
        !strncmp(path, systems[ARCADE_TATE].root, strlen(systems[ARCADE_TATE].root)) &&
        path[strlen(systems[ARCADE_TATE].root)] == '/')
        return ARCADE_TATE;
    if (systems[ARCADE].root &&
        !strncmp(path, systems[ARCADE].root, strlen(systems[ARCADE].root)) &&
        path[strlen(systems[ARCADE].root)] == '/')
        return ARCADE;
    if ((systems[SNES].root &&
         !strncmp(path, systems[SNES].root, strlen(systems[SNES].root)) &&
         path[strlen(systems[SNES].root)] == '/') ||
        !strncasecmp(path, "sd:/roms/snes/", 14) ||
        has_ext_ci(path, ".sfc") || has_ext_ci(path, ".smc") ||
        has_ext_ci(path, ".fig") || has_ext_ci(path, ".swc"))
        return SNES;
    if ((systems[GENESIS].root &&
         !strncmp(path, systems[GENESIS].root, strlen(systems[GENESIS].root)) &&
         path[strlen(systems[GENESIS].root)] == '/') ||
        !strncasecmp(path, "sd:/roms/genesis/", 17) ||
        !strncasecmp(path, "sd:/roms/gen/", 13) ||
        has_ext_ci(path, ".md") || has_ext_ci(path, ".gen") ||
        has_ext_ci(path, ".smd") || has_ext_ci(path, ".bin"))
        return GENESIS;
    return NES;
}

bool online_rom_entry_ensure_sha(online_rom_entry_t *e)
{
    if (!e) return false;
    if (e->sha256[0] != '\0') {
        e->sha_state = 1;
        return true;
    }
    if (e->sha_state == 2) return false;
    if (!e->path[0]) {
        e->sha_state = 2;
        return false;
    }
    uint32_t sz = 0;
    if (!online_rom_hash_file_for_core(e->core, e->path, e->sha256, &sz)) {
        e->sha256[0] = 0;
        e->sha_state = 2;
        return false;
    }
    e->size = sz;
    e->sha_state = 1;
    return true;
}

bool online_rom_resolve_entry(online_rom_entry_t *out, enum core core,
                              const char *path, const char *opt_title)
{
    if (!out || !path || !*path) return false;
    memset(out, 0, sizeof *out);
    out->core = core;
    const char *eng = engine_for_core_and_path(core, path);
    if (!eng) {
        if (core == ARCADE || core == ARCADE_TATE) eng = "fbalpha2012";
        else if (core == GENESIS) eng = "genplus-gx";
        else if (core == SNES) eng = "snes9xgx";
        else eng = "fceugx";
    }
    snprintf(out->engine, sizeof out->engine, "%s", eng);
    snprintf(out->path, sizeof out->path, "%s", path);
    if (opt_title && *opt_title)
        snprintf(out->title, sizeof out->title, "%s", opt_title);
    else
        rom_display_name(out->title, sizeof out->title, path);
    return online_rom_entry_ensure_sha(out);
}

void online_rom_index_init(online_rom_index_t *idx)
{
    memset(idx, 0, sizeof *idx);
}

void online_rom_index_free(online_rom_index_t *idx)
{
    free(idx->items);
    free(idx->buckets);
    memset(idx, 0, sizeof *idx);
}

static int rom_index_add_core_lazy(online_rom_index_t *idx, enum core core,
                                   const char *path, const char *opt_title,
                                   uint32_t opt_size)
{
    if (!idx || !path || !*path) return -1;
    int existing = rom_index_find_path(idx, path);
    if (existing >= 0) return existing;
    if (idx->count >= ONLINE_MAX_ROMS_LIMIT) return -1;

    const char *eng = engine_for_core_and_path(core, path);
    if (!eng) return -1;

    if (idx->count == idx->cap) {
        int next_cap = idx->cap ? idx->cap * 2 : 64;
        if (next_cap > ONLINE_MAX_ROMS_LIMIT) next_cap = ONLINE_MAX_ROMS_LIMIT;
        online_rom_entry_t *next = realloc(idx->items, (size_t)next_cap * sizeof *next);
        if (!next) return -1;
        idx->items = next;
        idx->cap = next_cap;
    }
    int pos = idx->count++;
    online_rom_entry_t *e = &idx->items[pos];
    memset(e, 0, sizeof *e);
    e->core = core;
    snprintf(e->engine, sizeof e->engine, "%s", eng);
    snprintf(e->path, sizeof e->path, "%s", path);
    if (opt_title && *opt_title)
        snprintf(e->title, sizeof e->title, "%s", opt_title);
    else
        rom_display_name(e->title, sizeof e->title, path);
    e->size = opt_size;
    e->sha_state = 0; /* Lazy SHA-256: computed on-demand */

    if (!idx->buckets || (idx->count * 2 >= idx->bucket_cap)) {
        rom_index_rehash(idx, idx->count * 2 + 64);
    } else {
        int mask = idx->bucket_cap - 1;
        uint32_t slot = fnv1a_path(e->path) & (uint32_t)mask;
        while (idx->buckets[slot] != 0) slot = (slot + 1u) & (uint32_t)mask;
        idx->buckets[slot] = pos + 1;
    }
    return pos;
}

int online_rom_index_add_entry(online_rom_index_t *idx, enum core core,
                               const char *path, const char *opt_title)
{
    return rom_index_add_core_lazy(idx, core, path, opt_title, 0);
}

static bool is_rom_filename_for_core(enum core core, const char *name)
{
    if (core == ARCADE || core == ARCADE_TATE) {
        return is_valid_arcade_game_zip(name);
    }
    if (core == SNES) {
        return has_ext_ci(name, ".sfc") || has_ext_ci(name, ".smc") ||
               has_ext_ci(name, ".fig") || has_ext_ci(name, ".swc") ||
               has_ext_ci(name, ".zip");
    }
    if (core == GENESIS) {
        return has_ext_ci(name, ".md") || has_ext_ci(name, ".gen") ||
               has_ext_ci(name, ".bin") || has_ext_ci(name, ".smd") ||
               has_ext_ci(name, ".zip");
    }
    return has_ext_ci(name, ".nes") || has_ext_ci(name, ".zip") ||
           has_ext_ci(name, ".unf") || has_ext_ci(name, ".unif");
}

int online_rom_index_scan_dir_for_core(online_rom_index_t *idx, enum core core,
                                       const char *dir_path, int max_depth)
{
    if (!idx || !dir_path || !*dir_path || max_depth < 0) return 0;
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    int added = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && idx->count < ONLINE_MAX_ROMS_LIMIT) {
        const char *name = de->d_name;
        if (name[0] == '.' || rom_is_hack_filename(name)) continue;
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
            if (max_depth > 0)
                added += online_rom_index_scan_dir_for_core(idx, core, full, max_depth - 1);
        } else if (S_ISREG(stp->st_mode) && stp->st_size > 0 && is_rom_filename_for_core(core, name)) {
            int before = idx->count;
            if (rom_index_add_core_lazy(idx, core, full, NULL, (uint32_t)stp->st_size) >= 0 &&
                idx->count > before)
                added++;
        }
    }
    closedir(d);
    return added;
}

int online_rom_index_scan_dir(online_rom_index_t *idx, const char *dir_path, int max_depth)
{
    return online_rom_index_scan_dir_for_core(idx, NES, dir_path, max_depth);
}

static online_rom_index_t *g_scan_idx;
static enum core g_scan_core;
static int rom_visit_cb(const char *path, const char *title)
{
    if (!g_scan_idx || g_scan_idx->count >= ONLINE_MAX_ROMS_LIMIT) return 0;
    rom_index_add_core_lazy(g_scan_idx, g_scan_core, path, title, 0);
    return 1;
}

int online_rom_index_scan_nes(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int before = idx->count;
    g_scan_idx = idx;
    g_scan_core = NES;
    scan_roms(NES, 0, rom_visit_cb);
    g_scan_idx = NULL;
    /* Also scan sd:/roms/nes if present on the user's SD card. */
    online_rom_index_scan_dir_for_core(idx, NES, "sd:/roms/nes", 2);
    return idx->count - before;
}

int online_rom_index_scan_snes(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int before = idx->count;
    g_scan_idx = idx;
    g_scan_core = SNES;
    scan_roms(SNES, 0, rom_visit_cb);
    g_scan_idx = NULL;
    /* Also scan sd:/roms/snes if present on the user's SD card. */
    online_rom_index_scan_dir_for_core(idx, SNES, "sd:/roms/snes", 2);
    return idx->count - before;
}

int online_rom_index_scan_genesis(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int before = idx->count;
    g_scan_idx = idx;
    g_scan_core = GENESIS;
    scan_roms(GENESIS, 0, rom_visit_cb);
    g_scan_idx = NULL;
    /* Also scan sd:/roms/genesis or sd:/roms/gen if present on the user's SD card. */
    online_rom_index_scan_dir_for_core(idx, GENESIS, "sd:/roms/genesis", 1);
    online_rom_index_scan_dir_for_core(idx, GENESIS, "sd:/roms/gen", 1);
    return idx->count - before;
}

int online_rom_index_scan_arcade(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int before = idx->count;
    g_scan_idx = idx;
    g_scan_core = ARCADE;
    scan_roms(ARCADE, 1, rom_visit_cb);
    g_scan_idx = NULL;
    /* Also scan all 5 wired-in Horizontal Arcade folders directly (skips BIOS-only zips). */
    for (size_t i = 0; i < ONLINE_ARCADE_SLOT_COUNT; i++) {
        char dir[ROM_PATH];
        snprintf(dir, sizeof dir, "%s/%s", systems[ARCADE].root, ONLINE_ARCADE_SLOTS[i].folder);
        online_rom_index_scan_dir_for_core(idx, ARCADE, dir, 0);
    }
    return idx->count - before;
}

int online_rom_index_scan_tate(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int before = idx->count;
    g_scan_idx = idx;
    g_scan_core = ARCADE_TATE;
    scan_roms(ARCADE_TATE, 0, rom_visit_cb);
    g_scan_idx = NULL;
    /* Also scan all 4 wired-in TATE Arcade folders directly (Neo Geo is Horizontal-only). */
    for (size_t i = 0; i < ONLINE_ARCADE_SLOT_COUNT; i++) {
        if (!ONLINE_ARCADE_SLOTS[i].dol_tate) continue;
        char dir[ROM_PATH];
        snprintf(dir, sizeof dir, "%s/%s", systems[ARCADE_TATE].root, ONLINE_ARCADE_SLOTS[i].folder);
        online_rom_index_scan_dir_for_core(idx, ARCADE_TATE, dir, 0);
    }
    return idx->count - before;
}

int online_rom_index_scan_all_online(online_rom_index_t *idx)
{
    if (!idx) return 0;
    int n = online_rom_index_scan_nes(idx);
    n += online_rom_index_scan_snes(idx);
    n += online_rom_index_scan_genesis(idx);
    n += online_rom_index_scan_arcade(idx);
    n += online_rom_index_scan_tate(idx);
    return n;
}

static void normalize_title_alnum(const char *src, char *dst, size_t cap)
{
    size_t n = 0;
    for (; src && *src && n + 1 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        if (isalnum(c)) dst[n++] = (char)tolower(c);
    }
    dst[n] = 0;
}

static bool title_matches_hint(const char *entry_title, const char *hint)
{
    if (!entry_title || !*entry_title || !hint || !*hint) return false;
    char na[96], nb[96];
    normalize_title_alnum(entry_title, na, sizeof na);
    normalize_title_alnum(hint, nb, sizeof nb);
    if (!na[0] || !nb[0]) return false;
    return strstr(na, nb) != NULL || strstr(nb, na) != NULL;
}

const online_rom_entry_t *online_rom_index_find_sha_cached(const online_rom_index_t *idx,
                                                           enum core core,
                                                           bool any_core,
                                                           const char *sha256_hex)
{
    if (!idx || !sha256_hex || strlen(sha256_hex) != 64) return NULL;
    for (int i = 0; i < idx->count; i++) {
        const online_rom_entry_t *e = &idx->items[i];
        if (!any_core && e->core != core) continue;
        if (e->sha256[0] && !strcasecmp(e->sha256, sha256_hex))
            return e;
    }
    return NULL;
}

const online_rom_entry_t *online_rom_index_match_room(const online_rom_index_t *idx,
                                                      enum core core,
                                                      const char *title_hint,
                                                      const char *sha256_hex,
                                                      bool full_scan)
{
    if (!idx || !sha256_hex || strlen(sha256_hex) != 64) return NULL;
    /* Pass 1: zero-I/O check of already-hashed entries in this core. */
    const online_rom_entry_t *hit = online_rom_index_find_sha_cached(idx, core, false, sha256_hex);
    if (hit) return hit;

    /* Pass 2: title-hint prioritized lazy hashing (hits on 1st file for matching filenames). */
    int unhashed_in_core = 0;
    for (int i = 0; i < idx->count; i++) {
        online_rom_entry_t *e = &idx->items[i];
        if (e->core != core || e->sha256[0] || e->sha_state == 2) continue;
        if (title_hint && *title_hint && title_matches_hint(e->title, title_hint)) {
            if (online_rom_entry_ensure_sha(e) && !strcasecmp(e->sha256, sha256_hex))
                return e;
        } else {
            unhashed_in_core++;
        }
    }

    /* Pass 3: full lazy scan of remaining unhashed entries in this core when joining
     * or when the core has a small library (<= 64 unhashed ROMs). */
    if (full_scan || unhashed_in_core <= 64) {
        for (int i = 0; i < idx->count; i++) {
            online_rom_entry_t *e = &idx->items[i];
            if (e->core != core || e->sha256[0] || e->sha_state == 2) continue;
            if (online_rom_entry_ensure_sha(e) && !strcasecmp(e->sha256, sha256_hex))
                return e;
        }
    }
    return NULL;
}

const online_rom_entry_t *online_rom_index_find_sha(const online_rom_index_t *idx,
                                                    const char *sha256_hex)
{
    if (!idx || !sha256_hex || strlen(sha256_hex) != 64) return NULL;
    const online_rom_entry_t *hit = online_rom_index_find_sha_cached(idx, NES, true, sha256_hex);
    if (hit) return hit;
    for (int i = 0; i < idx->count; i++) {
        online_rom_entry_t *e = &idx->items[i];
        if (e->sha256[0] || e->sha_state == 2) continue;
        if (online_rom_entry_ensure_sha(e) && !strcasecmp(e->sha256, sha256_hex))
            return e;
    }
    return NULL;
}

const online_rom_entry_t *online_rom_index_find_sha_for_core(const online_rom_index_t *idx,
                                                             enum core core,
                                                             const char *sha256_hex)
{
    return online_rom_index_match_room(idx, core, NULL, sha256_hex, true);
}

/* --------------- FCEUGX Launch Handoff (strictly FCEUGX only) -------------- */

static bool valid_hex_str(const char *s, size_t len)
{
    if (!s || strlen(s) != len) return false;
    for (size_t i = 0; i < len; i++) {
        if (hex_nibble(s[i]) < 0) return false;
    }
    return true;
}

static bool append_netplay_args(command_t *cmd, const online_launch_t *launch,
                                const char *relay_ip)
{
    char arg[128];
    if (!command_add(cmd, "--netplay=1")) return false;

    snprintf(arg, sizeof arg, "--role=%s", launch->role);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--slot=%d", launch->slot);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--relay=%s:%u", relay_ip, (unsigned)launch->relay_udp_port);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--room=%s", launch->room_code);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--session=%u", (unsigned)launch->session_id);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--token=%s", launch->udp_token);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--seed=%s", launch->seed);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--romsha=%s", launch->rom_sha256);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--region=%s", launch->video_timing);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--delay=%d", launch->delay);
    if (!command_add(cmd, arg)) return false;

    snprintf(arg, sizeof arg, "--mode=%s", launch->mode);
    if (!command_add(cmd, arg)) return false;

    if (launch->is_modded && launch->patch_path[0]) {
        char parg[ROM_PATH + 16];
        if (!valid_hex_str(launch->patch_sha256, 64)) return false;
        if (launch->base_rom_sha256[0] && !valid_hex_str(launch->base_rom_sha256, 64)) return false;

        snprintf(parg, sizeof parg, "--patch=%s", launch->patch_path);
        if (!command_add(cmd, parg)) return false;

        snprintf(arg, sizeof arg, "--patchsha=%s", launch->patch_sha256);
        if (!command_add(cmd, arg)) return false;

        if (launch->base_rom_sha256[0]) {
            snprintf(arg, sizeof arg, "--basesha=%s", launch->base_rom_sha256);
            if (!command_add(cmd, arg)) return false;
        }
        if (launch->patch_is_temp) {
            if (!command_add(cmd, "--patchtemp=1")) return false;
        }
    }

    return true;
}

static bool validate_common_launch(const online_launch_t *launch,
                                   const char *resolved_relay_ip,
                                   const char **relay_ip_out)
{
    if (launch->slot < 0 || launch->slot > 3) return false;
    if (strcmp(launch->role, "host") && strcmp(launch->role, "guest")) return false;
    if (launch->session_id == 0 || launch->relay_udp_port == 0) return false;
    if (!valid_hex_str(launch->udp_token, 32)) return false;
    if (!valid_hex_str(launch->seed, 8)) return false;
    if (!valid_hex_str(launch->rom_sha256, 64)) return false;
    if (launch->delay < 0 || launch->delay > 8) return false;
    if (strcmp(launch->mode, "lockstep") && strcmp(launch->mode, "rollback")) return false;
    if (strcmp(launch->video_timing, "ntsc") && strcmp(launch->video_timing, "pal")) return false;

    const char *relay_ip = (resolved_relay_ip && *resolved_relay_ip)
                           ? resolved_relay_ip : launch->relay_host;
    if (!relay_ip || !*relay_ip || strpbrk(relay_ip, " \t\r\n")) return false;
    *relay_ip_out = relay_ip;
    return true;
}

bool online_build_fceugx_command(command_t *cmd, const char *rom_path,
                                 const online_launch_t *launch,
                                 const char *resolved_relay_ip)
{
    if (!cmd || !rom_path || !launch) return false;
    memset(cmd, 0, sizeof *cmd);

    /* Hard constraint: strictly ONLY wired-in FCEUGX (NES / FDS). */
    enum core target_core;
    if (!strcasecmp(launch->system, "nes")) target_core = NES;
    else if (!strcasecmp(launch->system, "fds")) target_core = FDS;
    else return false;

    if (strcasecmp(launch->engine, "fceugx") != 0) return false;

    const char *relay_ip = NULL;
    if (!validate_common_launch(launch, resolved_relay_ip, &relay_ip)) return false;
    if (!game_command(cmd, target_core, rom_path)) return false;

    /* Verify argv[0] is strictly wired-in FCEUGX. */
    if (strcmp(cmd->bytes, "sd:/apps/fceugx/boot.dol") != 0) return false;
    return append_netplay_args(cmd, launch, relay_ip);
}

bool online_build_snes9xgx_command(command_t *cmd, const char *rom_path,
                                   const online_launch_t *launch,
                                   const char *resolved_relay_ip)
{
    if (!cmd || !rom_path || !launch) return false;
    memset(cmd, 0, sizeof *cmd);

    /* Hard constraint: strictly ONLY wired-in SNES9XGX (SNES). */
    if (strcasecmp(launch->system, "snes") != 0) return false;
    if (strcasecmp(launch->engine, "snes9xgx") != 0) return false;

    const char *relay_ip = NULL;
    if (!validate_common_launch(launch, resolved_relay_ip, &relay_ip)) return false;
    if (!game_command(cmd, SNES, rom_path)) return false;

    /* Verify argv[0] is strictly wired-in SNES9XGX. */
    if (strcmp(cmd->bytes, "sd:/apps/snes9xgx/boot.dol") != 0) return false;
    return append_netplay_args(cmd, launch, relay_ip);
}

bool online_build_genplusgx_command(command_t *cmd, const char *rom_path,
                                    const online_launch_t *launch,
                                    const char *resolved_relay_ip)
{
    if (!cmd || !rom_path || !launch) return false;
    memset(cmd, 0, sizeof *cmd);

    /* Hard constraint: strictly ONLY wired-in Genesis Plus GX (Genesis). */
    if (strcasecmp(launch->system, "genesis") != 0) return false;
    if (strcasecmp(launch->engine, "genplus-gx") != 0) return false;

    const char *relay_ip = NULL;
    if (!validate_common_launch(launch, resolved_relay_ip, &relay_ip)) return false;
    if (!game_command(cmd, GENESIS, rom_path)) return false;

    /* Verify argv[0] is strictly wired-in Genesis Plus GX. */
    if (strcmp(cmd->bytes, "sd:/apps/genplus-gx/boot.dol") != 0) return false;
    return append_netplay_args(cmd, launch, relay_ip);
}

bool online_build_arcade_command(command_t *cmd, const char *rom_path,
                                 const online_launch_t *launch,
                                 const char *resolved_relay_ip)
{
    if (!cmd || !rom_path || !launch) return false;
    memset(cmd, 0, sizeof *cmd);

    /* Hard constraint: strictly ONLY our 5 wired-in Arcade engines across 9 Horizontal + TATE slots. */
    bool is_tate = !strcasecmp(launch->system, "tate");
    bool is_arc  = !strcasecmp(launch->system, "arcade");
    if (!is_tate && !is_arc) return false;

    const char *expected_dol = online_arcade_dol_for_engine(launch->system, launch->engine);
    if (!expected_dol) return false;

    const char *expected_orient = is_tate ? "tate" : "horizontal";
    if (launch->orientation[0] && strcasecmp(launch->orientation, expected_orient) != 0)
        return false;

    const char *relay_ip = NULL;
    if (!validate_common_launch(launch, resolved_relay_ip, &relay_ip)) return false;

    enum core target_core = is_tate ? ARCADE_TATE : ARCADE;
    if (!game_command(cmd, target_core, rom_path)) return false;

    /* Verify argv[0] is strictly the exact wired-in RetroArch Arcade/TATE DOL path. */
    if (strcmp(cmd->bytes, expected_dol) != 0) return false;

    if (!append_netplay_args(cmd, launch, relay_ip)) return false;

    char extra[64];
    snprintf(extra, sizeof extra, "--engine=%s", launch->engine);
    if (!command_add(cmd, extra)) return false;

    snprintf(extra, sizeof extra, "--orientation=%s", expected_orient);
    if (!command_add(cmd, extra)) return false;

    return true;
}

bool online_build_netplay_command(command_t *cmd, const char *rom_path,
                                  const online_launch_t *launch,
                                  const char *resolved_relay_ip)
{
    if (!launch) return false;
    if (!strcasecmp(launch->system, "snes") && !strcasecmp(launch->engine, "snes9xgx"))
        return online_build_snes9xgx_command(cmd, rom_path, launch, resolved_relay_ip);
    if (!strcasecmp(launch->system, "genesis") && !strcasecmp(launch->engine, "genplus-gx"))
        return online_build_genplusgx_command(cmd, rom_path, launch, resolved_relay_ip);
    if ((!strcasecmp(launch->system, "arcade") || !strcasecmp(launch->system, "tate")) &&
        online_arcade_dol_for_engine(launch->system, launch->engine) != NULL)
        return online_build_arcade_command(cmd, rom_path, launch, resolved_relay_ip);
    if ((!strcasecmp(launch->system, "nes") || !strcasecmp(launch->system, "fds")) &&
        !strcasecmp(launch->engine, "fceugx"))
        return online_build_fceugx_command(cmd, rom_path, launch, resolved_relay_ip);
    return false;
}

bool online_write_handoff_cfg(const char *path, const char *rom_path,
                              const online_launch_t *launch,
                              const char *resolved_relay_ip)
{
    if (!path || !*path || !rom_path || !launch) return false;
    bool is_fceugx = !strcasecmp(launch->engine, "fceugx") &&
                     (!strcasecmp(launch->system, "nes") || !strcasecmp(launch->system, "fds"));
    bool is_snes9x = !strcasecmp(launch->engine, "snes9xgx") &&
                     !strcasecmp(launch->system, "snes");
    bool is_genplus = !strcasecmp(launch->engine, "genplus-gx") &&
                      !strcasecmp(launch->system, "genesis");
    const char *arcade_dol = online_arcade_dol_for_engine(launch->system, launch->engine);
    bool is_arcade = (arcade_dol != NULL);
    if (!is_fceugx && !is_snes9x && !is_genplus && !is_arcade) return false;
    ensure_parent_dir(path);
    const char *relay_ip = (resolved_relay_ip && *resolved_relay_ip)
                           ? resolved_relay_ip : launch->relay_host;
    int input_bytes = launch->input_bytes > 0 ? launch->input_bytes
                                              : ((is_snes9x || is_genplus || is_arcade) ? 2 : 1);
    const char *orientation = launch->orientation[0]
                              ? launch->orientation
                              : (!strcasecmp(launch->system, "tate") ? "tate" : "horizontal");
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    int ok = fprintf(f,
        "netplay = 1\n"
        "system = %s\n"
        "engine = %s\n"
        "orientation = %s\n"
        "input_bytes = %d\n"
        "rom_path = %s\n"
        "title = %s\n"
        "peer = %s\n"
        "role = %s\n"
        "slot = %d\n"
        "room = %s\n"
        "session_id = %u\n"
        "udp_token = %s\n"
        "seed = %s\n"
        "rom_sha256 = %s\n"
        "video_timing = %s\n"
        "delay = %d\n"
        "mode = %s\n"
        "relay_host = %s\n"
        "relay_udp_port = %u\n"
        "relay = %s:%u\n",
        launch->system, launch->engine, orientation, input_bytes, rom_path,
        launch->title, launch->peer_handle,
        launch->role, launch->slot, launch->room_code,
        (unsigned)launch->session_id, launch->udp_token,
        launch->seed, launch->rom_sha256,
        launch->video_timing, launch->delay, launch->mode,
        relay_ip, (unsigned)launch->relay_udp_port,
        relay_ip, (unsigned)launch->relay_udp_port) > 0;
    if (ok && is_arcade && arcade_dol) {
        ok = fprintf(f, "dol_path = %s\n", arcade_dol) > 0;
    }
    if (ok && launch->bios_name[0]) {
        ok = fprintf(f, "bios_name = %s\n", launch->bios_name) > 0;
    }
    if (ok && launch->bios_sha256[0]) {
        ok = fprintf(f, "bios_sha256 = %s\n", launch->bios_sha256) > 0;
    }
    if (ok && launch->is_modded && launch->patch_path[0]) {
        ok = fprintf(f,
            "is_modded = 1\n"
            "base_rom_sha256 = %s\n"
            "patch_path = %s\n"
            "patch_sha256 = %s\n"
            "patch_name = %s\n"
            "patch_is_temp = %d\n",
            launch->base_rom_sha256,
            launch->patch_path,
            launch->patch_sha256,
            launch->patch_name,
            launch->patch_is_temp ? 1 : 0) > 0;
    }
    return fclose(f) == 0 && ok;
}
