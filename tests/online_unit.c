/*
 * Comprehensive host unit tests for Scanline Online Stage 2:
 * - RFC 8032 Ed25519 official test vectors + tamper rejection
 * - SD keypair (online.key), profile (online.cfg), social cache persistence
 * - NES ROM SHA-256 hashing (.nes raw & .zip DEFLATE/STORE identical digest) + auto-matching
 * - FCEUGX launch handoff (argv[0..14] + netplay.cfg + strict wired-in engine enforcement)
 * - 240p CRT UI overscan audit (ALL 4 screens + tabs + popups strictly within x:16..304, y:16..224)
 * - Online UI interactive state machine (tabs, arcade tag grid, 4-char code entry, host popup)
 */
#include "../source/ed25519.h"
#include "../source/online_patch.h"
#include "../source/online_store.h"
#include "../source/online_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

static void test_ed25519_rfc8032(void)
{
    /* RFC 8032 Section 7.1 Test Vector 1 (empty message) */
    const char *seed1_hex = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
    const char *pub1_hex  = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
    const char *sig1_hex  = "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b";
    uint8_t seed[32], pub[32], exp_pub[32], sig[64], exp_sig[64];
    assert(online_hex_decode(seed1_hex, 64, seed, 32));
    assert(online_hex_decode(pub1_hex, 64, exp_pub, 32));
    assert(online_hex_decode(sig1_hex, 128, exp_sig, 64));

    ed25519_public_key(pub, seed);
    assert(memcmp(pub, exp_pub, 32) == 0);
    ed25519_sign(sig, (const uint8_t *)"", 0, seed, pub);
    assert(memcmp(sig, exp_sig, 64) == 0);
    assert(ed25519_verify(sig, (const uint8_t *)"", 0, pub) == 1);

    /* RFC 8032 Section 7.1 Test Vector 2 (1-byte message 0x72) */
    const char *seed2_hex = "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb";
    const char *pub2_hex  = "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";
    const char *sig2_hex  = "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                            "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00";
    uint8_t msg2[1] = { 0x72 };
    assert(online_hex_decode(seed2_hex, 64, seed, 32));
    assert(online_hex_decode(pub2_hex, 64, exp_pub, 32));
    assert(online_hex_decode(sig2_hex, 128, exp_sig, 64));

    ed25519_public_key(pub, seed);
    assert(memcmp(pub, exp_pub, 32) == 0);
    ed25519_sign(sig, msg2, 1, seed, pub);
    assert(memcmp(sig, exp_sig, 64) == 0);
    assert(ed25519_verify(sig, msg2, 1, pub) == 1);

    /* Tamper rejection */
    sig[0] ^= 0x01;
    assert(ed25519_verify(sig, msg2, 1, pub) == 0);
    sig[0] ^= 0x01;
    msg2[0] ^= 0x01;
    assert(ed25519_verify(sig, msg2, 1, pub) == 0);

    puts("[PASS] Ed25519 RFC 8032 vectors + tamper rejection");
}

static void write_minimal_zip_deflate(const char *zip_path, const char *entry_name,
                                      const uint8_t *data, size_t len)
{
    size_t comp_cap = len + 1024;
    uint8_t *comp = malloc(comp_cap);
    assert(comp != NULL);
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    assert(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    zs.next_in = (Bytef *)data;
    zs.avail_in = (uInt)len;
    zs.next_out = comp;
    zs.avail_out = (uInt)comp_cap;
    assert(deflate(&zs, Z_FINISH) == Z_STREAM_END);
    uint32_t csize = (uint32_t)(comp_cap - zs.avail_out);
    deflateEnd(&zs);

    uint32_t crc = (uint32_t)crc32(0L, data, (uInt)len);
    uint16_t nlen = (uint16_t)strlen(entry_name);
    uint8_t hdr[30];
    memset(hdr, 0, sizeof hdr);
    hdr[0] = 0x50; hdr[1] = 0x4b; hdr[2] = 0x03; hdr[3] = 0x04;
    hdr[4] = 20;
    hdr[8] = 8; /* DEFLATE */
    hdr[14] = (uint8_t)(crc & 0xff); hdr[15] = (uint8_t)((crc >> 8) & 0xff);
    hdr[16] = (uint8_t)((crc >> 16) & 0xff); hdr[17] = (uint8_t)((crc >> 24) & 0xff);
    hdr[18] = (uint8_t)(csize & 0xff); hdr[19] = (uint8_t)((csize >> 8) & 0xff);
    hdr[20] = (uint8_t)((csize >> 16) & 0xff); hdr[21] = (uint8_t)((csize >> 24) & 0xff);
    hdr[22] = (uint8_t)(len & 0xff); hdr[23] = (uint8_t)((len >> 8) & 0xff);
    hdr[24] = (uint8_t)((len >> 16) & 0xff); hdr[25] = (uint8_t)((len >> 24) & 0xff);
    hdr[26] = (uint8_t)(nlen & 0xff); hdr[27] = (uint8_t)((nlen >> 8) & 0xff);

    FILE *f = fopen(zip_path, "wb");
    assert(f != NULL);
    assert(fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr);
    assert(fwrite(entry_name, 1, nlen, f) == nlen);
    assert(fwrite(comp, 1, csize, f) == csize);
    assert(fclose(f) == 0);
    free(comp);
}

static void test_identity_profile_and_rom_matching(void)
{
    mkdir("sd:", 0777);
    mkdir("sd:/menu240", 0777);
    mkdir("sd:/roms", 0777);
    mkdir("sd:/roms/nes", 0777);

    online_identity_t id1, id2;
    assert(online_identity_load_or_create(&id1, ONLINE_KEY_FILE, NULL));
    assert(id1.key_loaded && id1.key_on_sd);
    assert(strlen(id1.pub_hex) == 64);

    /* Reload must yield exact same keypair */
    assert(online_identity_load_or_create(&id2, ONLINE_KEY_FILE, NULL));
    assert(memcmp(id1.seed, id2.seed, 32) == 0);
    assert(memcmp(id1.pub, id2.pub, 32) == 0);
    assert(strcmp(id1.pub_hex, id2.pub_hex) == 0);

    /* Profile save/load round-trip */
    online_profile_t p1, p2;
    online_profile_defaults(&p1);
    strcpy(p1.tag, "JOEL");
    strcpy(p1.discriminator, "4821");
    strcpy(p1.player_id, "0123456789abcdef");
    p1.color = ONLINE_COLOR_GREEN;
    p1.icon = ONLINE_ICON_PAD;
    p1.region = ONLINE_REGION_EU;
    p1.profile_set = true;
    strcpy(p1.server_url, "http://127.0.0.1:8080");
    online_profile_rebuild_handle(&p1);
    assert(online_profile_save(&p1, ONLINE_CFG_FILE));

    assert(online_profile_load(&p2, ONLINE_CFG_FILE));
    assert(strcmp(p2.tag, "JOEL") == 0);
    assert(strcmp(p2.discriminator, "4821") == 0);
    assert(strcmp(p2.handle, "JOEL#4821") == 0);
    assert(p2.color == ONLINE_COLOR_GREEN);
    assert(p2.icon == ONLINE_ICON_PAD);
    assert(p2.region == ONLINE_REGION_EU);
    assert(strcmp(p2.server_url, "http://127.0.0.1:8080") == 0);

    /* Social cache round-trip */
    online_social_cache_t sc1, sc2;
    memset(&sc1, 0, sizeof sc1);
    sc1.friend_count = 1;
    strcpy(sc1.friends[0].player_id, "aabbccddeeff0011");
    strcpy(sc1.friends[0].handle, "CRT_KID#1092");
    sc1.friends[0].color = ONLINE_COLOR_CYAN;
    sc1.friends[0].icon = ONLINE_ICON_PAD;
    sc1.friends[0].region = ONLINE_REGION_USE;
    sc1.block_count = 1;
    strcpy(sc1.blocks[0].player_id, "9988776655443322");
    strcpy(sc1.blocks[0].handle, "TROLL#9999");
    assert(online_social_save(&sc1, ONLINE_SOCIAL_FILE));
    assert(online_social_load(&sc2, ONLINE_SOCIAL_FILE));
    assert(sc2.friend_count == 1 && strcmp(sc2.friends[0].handle, "CRT_KID#1092") == 0);
    assert(sc2.block_count == 1 && strcmp(sc2.blocks[0].handle, "TROLL#9999") == 0);

    /* Raw .nes and DEFLATE .zip containing identical .nes MUST yield identical SHA-256 */
    uint8_t rom_bytes[256];
    memset(rom_bytes, 0, sizeof rom_bytes);
    memcpy(rom_bytes, "NES\x1a\x02\x01\x01\x00", 8);
    for (size_t i = 16; i < sizeof rom_bytes; i++) rom_bytes[i] = (uint8_t)((i * 37) ^ 0x5a);

    FILE *rf = fopen("sd:/roms/nes/Contra (USA).nes", "wb");
    assert(rf != NULL);
    assert(fwrite(rom_bytes, 1, sizeof rom_bytes, rf) == sizeof rom_bytes);
    fclose(rf);

    write_minimal_zip_deflate("sd:/roms/nes/Contra (USA).zip", "Contra (USA).nes",
                              rom_bytes, sizeof rom_bytes);

    char sha_nes[65], sha_zip[65];
    uint32_t sz_nes = 0, sz_zip = 0;
    assert(online_rom_hash_file("sd:/roms/nes/Contra (USA).nes", sha_nes, &sz_nes));
    assert(online_rom_hash_file("sd:/roms/nes/Contra (USA).zip", sha_zip, &sz_zip));
    assert(sz_nes == sizeof rom_bytes && sz_zip == sizeof rom_bytes);
    assert(strcmp(sha_nes, sha_zip) == 0);

    online_rom_index_t idx;
    online_rom_index_init(&idx);
    int found = online_rom_index_scan_dir(&idx, "sd:/roms/nes", 1);
    assert(found == 2);
    const online_rom_entry_t *m = online_rom_index_find_sha(&idx, sha_nes);
    assert(m != NULL);
    assert(strstr(m->title, "Contra") != NULL);
    online_rom_index_free(&idx);

    puts("[PASS] SD keypair, profile, social cache & NES .nes/.zip SHA-256 auto-matching");
}

static size_t encode_bps_varint(uint64_t v, uint8_t *out)
{
    size_t n = 0;
    for (;;) {
        uint8_t x = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v == 0) {
            out[n++] = (uint8_t)(x | 0x80u);
            return n;
        }
        out[n++] = x;
        v -= 1;
    }
}

static size_t build_synthetic_bps(const uint8_t *base, size_t base_len,
                                  const uint8_t *target, size_t target_len,
                                  uint8_t *out)
{
    size_t pos = 0;
    memcpy(out + pos, "BPS1", 4); pos += 4;
    pos += encode_bps_varint(base_len, out + pos);
    pos += encode_bps_varint(target_len, out + pos);
    pos += encode_bps_varint(0, out + pos); /* metadataSize = 0 */

    /* Action 1: SourceRead first 16 bytes (header) */
    pos += encode_bps_varint(((16u - 1u) << 2) | 0u, out + pos);
    /* Action 2: TargetRead next 4 bytes (modified region) */
    pos += encode_bps_varint(((4u - 1u) << 2) | 1u, out + pos);
    memcpy(out + pos, target + 16, 4); pos += 4;
    /* Action 3: SourceCopy bytes [20..36) from offset 20 (delta +20) */
    pos += encode_bps_varint(((16u - 1u) << 2) | 2u, out + pos);
    pos += encode_bps_varint((20u << 1) | 0u, out + pos);
    /* Action 4: TargetCopy 8 bytes from out[16..24) (delta +16) */
    pos += encode_bps_varint(((8u - 1u) << 2) | 3u, out + pos);
    pos += encode_bps_varint((16u << 1) | 0u, out + pos);
    /* Action 5: TargetRead remaining bytes */
    size_t rem = target_len - 44;
    pos += encode_bps_varint(((rem - 1u) << 2) | 1u, out + pos);
    memcpy(out + pos, target + 44, rem); pos += rem;

    uint32_t scrc = online_patch_crc32(base, base_len);
    uint32_t tcrc = online_patch_crc32(target, target_len);
    out[pos++] = (uint8_t)(scrc & 0xff); out[pos++] = (uint8_t)((scrc >> 8) & 0xff);
    out[pos++] = (uint8_t)((scrc >> 16) & 0xff); out[pos++] = (uint8_t)((scrc >> 24) & 0xff);
    out[pos++] = (uint8_t)(tcrc & 0xff); out[pos++] = (uint8_t)((tcrc >> 8) & 0xff);
    out[pos++] = (uint8_t)((tcrc >> 16) & 0xff); out[pos++] = (uint8_t)((tcrc >> 24) & 0xff);

    uint32_t pcrc = online_patch_crc32(out, pos);
    out[pos++] = (uint8_t)(pcrc & 0xff); out[pos++] = (uint8_t)((pcrc >> 8) & 0xff);
    out[pos++] = (uint8_t)((pcrc >> 16) & 0xff); out[pos++] = (uint8_t)((pcrc >> 24) & 0xff);
    return pos;
}

static void test_ips_bps_soft_patch_and_discovery(void)
{
    /* Synthetic base NES ROM (never modified on disk!) */
    uint8_t base_rom[256];
    memset(base_rom, 0, sizeof base_rom);
    memcpy(base_rom, "NES\x1a\x01\x01\x01\x00", 8);
    for (size_t i = 16; i < sizeof base_rom; i++) base_rom[i] = (uint8_t)((i * 19 + 7) & 0xff);

    FILE *rf = fopen("sd:/roms/nes/SynthBase.nes", "wb");
    assert(rf != NULL);
    assert(fwrite(base_rom, 1, sizeof base_rom, rf) == sizeof base_rom);
    fclose(rf);

    char orig_disk_sha[65];
    assert(online_rom_hash_file("sd:/roms/nes/SynthBase.nes", orig_disk_sha, NULL));

    /* 1. Synthetic IPS patch with literal + RLE records */
    const uint8_t ips[] = {
        'P','A','T','C','H',
        0x00, 0x00, 0x10, 0x00, 0x04, 0xde, 0xad, 0xbe, 0xef, /* literal @ 16 */
        0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x08, 0x77,       /* RLE 8x 0x77 @ 64 */
        'E','O','F'
    };
    online_patch_info_t ips_info;
    assert(online_patch_validate(ips, sizeof ips, &ips_info));
    assert(ips_info.format == ONLINE_PATCH_FMT_IPS);

    uint8_t *ips_out = NULL;
    size_t ips_out_len = 0;
    char base_sha[65], patch_sha[65], patched_sha[65];
    assert(online_patch_apply(base_rom, sizeof base_rom, ips, sizeof ips,
                              &ips_out, &ips_out_len, base_sha, patch_sha, patched_sha));
    assert(ips_out_len == sizeof base_rom);
    assert(strcmp(base_sha, orig_disk_sha) == 0);
    assert(strcmp(patched_sha, base_sha) != 0);
    assert(ips_out[16] == 0xde && ips_out[17] == 0xad && ips_out[18] == 0xbe && ips_out[19] == 0xef);
    for (int i = 0; i < 8; i++) assert(ips_out[64 + i] == 0x77);
    free(ips_out);

    /* 2. Synthetic BPS patch exercising SourceRead, TargetRead, SourceCopy, TargetCopy + CRC32 */
    uint8_t target_rom[256];
    memcpy(target_rom, base_rom, sizeof base_rom);
    target_rom[16] = 0x11; target_rom[17] = 0x22; target_rom[18] = 0x33; target_rom[19] = 0x44;
    /* Bytes [36..44) match [16..24) for TargetCopy test */
    memcpy(target_rom + 36, target_rom + 16, 8);
    target_rom[120] ^= 0xff;

    uint8_t bps[512];
    size_t bps_len = build_synthetic_bps(base_rom, sizeof base_rom, target_rom, sizeof target_rom, bps);
    online_patch_info_t bps_info;
    assert(online_patch_validate(bps, bps_len, &bps_info));
    assert(bps_info.format == ONLINE_PATCH_FMT_BPS && bps_info.has_crc32);

    uint8_t *bps_out = NULL;
    size_t bps_out_len = 0;
    char bps_patched_sha[65];
    assert(online_patch_apply(base_rom, sizeof base_rom, bps, bps_len,
                              &bps_out, &bps_out_len, NULL, NULL, bps_patched_sha));
    assert(bps_out_len == sizeof target_rom);
    assert(memcmp(bps_out, target_rom, sizeof target_rom) == 0);
    free(bps_out);

    /* 3. Rejection checks: NES ROM as patch, corrupted BPS CRC32, truncated IPS, oversized >256KB */
    assert(!online_patch_validate(base_rom, sizeof base_rom, NULL));
    bps[bps_len - 1] ^= 0x01;
    assert(!online_patch_validate(bps, bps_len, NULL));
    bps[bps_len - 1] ^= 0x01;
    assert(!online_patch_validate(ips, sizeof ips - 2, NULL));

    /* Wrong base ROM rejected by BPS source CRC32 check */
    uint8_t wrong_rom[256];
    memcpy(wrong_rom, base_rom, sizeof base_rom);
    wrong_rom[200] ^= 0x55;
    assert(!online_patch_apply(wrong_rom, sizeof wrong_rom, bps, bps_len,
                               &bps_out, &bps_out_len, NULL, NULL, NULL));

    uint8_t *huge = calloc(1, ONLINE_PATCH_MAX_SIZE + 32);
    assert(huge != NULL);
    memcpy(huge, "PATCH", 5);
    memcpy(huge + ONLINE_PATCH_MAX_SIZE + 29, "EOF", 3);
    assert(!online_patch_validate(huge, ONLINE_PATCH_MAX_SIZE + 32, NULL));
    free(huge);

    /* 4. sd:/patches/nes/ auto-creation & user patch discovery (skips invalid & oversized files!) */
    online_patch_ensure_dirs();
    struct stat st;
    assert(stat("sd:/patches/nes", &st) == 0 && S_ISDIR(st.st_mode));
    assert(online_patch_write_file("sd:/patches/nes/SYNTH_COOP.IPS", ips, sizeof ips));
    assert(online_patch_write_file("sd:/patches/nes/SYNTH_PAL.BPS", bps, bps_len));
    /* Write a fake invalid .ips file (ROM bytes) that must be ignored by scanner */
    FILE *badf = fopen("sd:/patches/nes/NOT_A_PATCH.IPS", "wb");
    assert(badf != NULL);
    assert(fwrite(base_rom, 1, sizeof base_rom, badf) == sizeof base_rom);
    fclose(badf);

    online_patch_index_t pidx;
    online_patch_index_init(&pidx);
    int pfound = online_patch_index_scan_nes(&pidx);
    assert(pfound == 2);
    assert(online_patch_index_find_sha(&pidx, ips_info.sha256) != NULL);
    assert(online_patch_index_find_sha(&pidx, bps_info.sha256) != NULL);

    /* High-level compute_hashes leaves original stock ROM byte-for-byte untouched on disk */
    char f_base[65], f_pat[65], f_patched[65], after_disk_sha[65];
    assert(online_patch_compute_hashes("sd:/roms/nes/SynthBase.nes",
                                       "sd:/patches/nes/SYNTH_COOP.IPS",
                                       f_base, f_pat, f_patched, NULL));
    assert(strcmp(f_base, orig_disk_sha) == 0);
    assert(strcmp(f_patched, patched_sha) == 0);
    assert(online_rom_hash_file("sd:/roms/nes/SynthBase.nes", after_disk_sha, NULL));
    assert(strcmp(after_disk_sha, orig_disk_sha) == 0);

    /* Patch filename sanitizer blocks traversal */
    char safe[64];
    assert(online_patch_sanitize_name("SYNTH_COOP.IPS", safe, sizeof safe));
    assert(!online_patch_sanitize_name("../evil.ips", safe, sizeof safe));
    assert(!online_patch_sanitize_name("bad/path.bps", safe, sizeof safe));
    assert(!online_patch_sanitize_name("game.nes", safe, sizeof safe));

    online_patch_index_free(&pidx);
    puts("[PASS] IPS + BPS soft-patcher, CRC32/size guards & sd:/patches/nes/ auto-discovery");
}

static void test_fceugx_launch_handoff(void)
{
    online_launch_t ln;
    memset(&ln, 0, sizeof ln);
    ln.session_id = 305419896u;
    strcpy(ln.udp_token, "0123456789abcdef0123456789abcdef");
    ln.slot = 0;
    strcpy(ln.role, "host");
    strcpy(ln.room_code, "K7M2");
    strcpy(ln.seed, "deadbeef");
    strcpy(ln.rom_sha256, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(ln.system, "nes");
    strcpy(ln.engine, "fceugx");
    strcpy(ln.video_timing, "ntsc");
    ln.delay = 2;
    strcpy(ln.mode, "lockstep");
    strcpy(ln.relay_host, "203.0.113.10");
    ln.relay_udp_port = 4242;
    strcpy(ln.title, "Contra");
    strcpy(ln.peer_handle, "CRT_KID#1092");

    command_t cmd;
    assert(online_build_fceugx_command(&cmd, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));
    assert(cmd.count == 15);

    /* Walk null-separated argv strings */
    const char *args[16];
    int argc = 0;
    const char *p = cmd.bytes;
    while (p < cmd.bytes + cmd.length && argc < 16) {
        args[argc++] = p;
        p += strlen(p) + 1;
    }
    assert(argc == 15);
    assert(strcmp(args[0], "sd:/apps/fceugx/boot.dol") == 0);
    assert(strcmp(args[1], "sd:/roms/nes") == 0);
    assert(strcmp(args[2], "Contra (USA).nes") == 0);
    assert(strcmp(args[3], "--netplay=1") == 0);
    assert(strcmp(args[4], "--role=host") == 0);
    assert(strcmp(args[5], "--slot=0") == 0);
    assert(strcmp(args[6], "--relay=203.0.113.10:4242") == 0);
    assert(strcmp(args[7], "--room=K7M2") == 0);
    assert(strcmp(args[8], "--session=305419896") == 0);
    assert(strcmp(args[9], "--token=0123456789abcdef0123456789abcdef") == 0);
    assert(strcmp(args[10], "--seed=deadbeef") == 0);
    assert(strcmp(args[11], "--romsha=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == 0);
    assert(strcmp(args[12], "--region=ntsc") == 0);
    assert(strcmp(args[13], "--delay=2") == 0);
    assert(strcmp(args[14], "--mode=lockstep") == 0);

    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));

    /* Modded FCEUGX handoff includes --patch=, --patchsha=, --basesha=, --patchtemp=1 */
    ln.is_modded = true;
    strcpy(ln.base_rom_sha256, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    strcpy(ln.patch_sha256, "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    strcpy(ln.patch_path, "sd:/menu240/netplay_temp.ips");
    strcpy(ln.patch_name, "SYNTH_COOP.IPS");
    ln.patch_is_temp = true;
    assert(online_build_fceugx_command(&cmd, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));
    assert(cmd.count == 19);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));
    ln.is_modded = false;
    ln.patch_path[0] = 0;

    /* Strictly reject any non-wired / non-FCEUGX emulator */
    strcpy(ln.engine, "otheremu");
    assert(!online_build_fceugx_command(&cmd, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));
    strcpy(ln.engine, "fceugx");
    strcpy(ln.system, "snes");
    assert(!online_build_fceugx_command(&cmd, "sd:/roms/nes/Contra (USA).nes", &ln, "203.0.113.10"));

    puts("[PASS] FCEUGX launch handoff argv/cfg & wired-in emulator enforcement");
}

static void assert_safe_bounds(const char *label, const online_canvas_t *c)
{
    if (c->min_x < ONLINE_SAFE_X0 || c->max_x > ONLINE_SAFE_X1 ||
        c->min_y < ONLINE_SAFE_Y0 || c->max_y > ONLINE_SAFE_Y1) {
        fprintf(stderr, "OVERSCAN FAIL [%s]: x=%d..%d (limit %d..%d), y=%d..%d (limit %d..%d)\n",
                label, c->min_x, c->max_x, ONLINE_SAFE_X0, ONLINE_SAFE_X1,
                c->min_y, c->max_y, ONLINE_SAFE_Y0, ONLINE_SAFE_Y1);
        abort();
    }
    printf("  [SAFE OK] %-22s x=%d..%d, y=%d..%d\n", label, c->min_x, c->max_x, c->min_y, c->max_y);
}

static void test_ui_overscan_and_navigation(void)
{
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, false, "USB PAD");
    online_ui_load_demo_state(ui);

    /* Screen 1: Lobbies Browser */
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
    ui->popup = ONLINE_POPUP_NONE;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("01-lobby-browser", &canvas);

    /* Friends tab + Blocks view */
    ui->tab = ONLINE_TAB_FRIENDS;
    ui->social.friend_count = 1;
    strcpy(ui->social.friends[0].handle, "CRT_KID#1092");
    strcpy(ui->social.friends[0].status, "in_lobby");
    strcpy(ui->social.friends[0].room_code, "K7M2");
    strcpy(ui->social.friends[0].title, "CONTRA");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("01b-friends-tab", &canvas);

    ui->show_blocks = true;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("01c-blocks-tab", &canvas);
    ui->show_blocks = false;

    /* Screen 2: Waiting Room (both P1 & P2 present, and P2 empty) */
    ui->screen = ONLINE_SCR_WAITING;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("02-waiting-room", &canvas);

    ui->active_room.player_count = 1;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("02b-waiting-p1-only", &canvas);
    ui->active_room.player_count = 2;

    /* Screen 3: Arcade Gamer Tag Setup */
    ui->screen = ONLINE_SCR_TAG_SETUP;
    ui->tab = ONLINE_TAB_PROFILE;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("03-player-tag", &canvas);

    /* Screen 4: Online Pause & Exit Confirmation */
    ui->screen = ONLINE_SCR_PAUSE;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("04-online-pause", &canvas);

    /* Popups: 4-Char Code, Host Room, Add Friend */
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_LOBBIES;
    ui->popup = ONLINE_POPUP_CODE;
    strcpy(ui->code_buf, "K7M");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("popup-code-entry", &canvas);

    ui->popup = ONLINE_POPUP_HOST;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("popup-host-room", &canvas);

    ui->popup = ONLINE_POPUP_ADD_FRIEND;
    strcpy(ui->friend_buf, "CRT_KID#1092");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("popup-add-friend", &canvas);

    /* Stage 5: [MOD] Lobby Browser (ALL / CLASSIC / MODDED), User Patch Picker, Host Patch Prompt */
    online_ui_load_demo_mod_state(ui, "mod-lobbies");
    ui->mod_filter = ONLINE_FILTER_ALL;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05a-mod-lobbies-all", &canvas);

    online_ui_handle_input(ui, OK_RIGHT, false);
    assert(ui->mod_filter == ONLINE_FILTER_CLASSIC);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05b-mod-lobbies-classic", &canvas);

    online_ui_handle_input(ui, OK_RIGHT, false);
    assert(ui->mod_filter == ONLINE_FILTER_MODDED);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05c-mod-lobbies-modded", &canvas);

    online_ui_load_demo_mod_state(ui, "patch-picker");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05d-patch-picker-empty", &canvas);

    /* Scan synthetic patches created in sd:/patches/nes/ and draw populated Patch Picker */
    online_patch_index_free(&ui->patches);
    online_patch_index_scan_nes(&ui->patches);
    assert(ui->patches.count >= 2);
    ui->patch_picker_sel = 1;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05e-patch-picker-sd", &canvas);

    online_ui_load_demo_mod_state(ui, "host-patch");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05f-host-patch-prompt", &canvas);
    /* Toggle optional Save-to-SD inside Host Patch prompt */
    online_ui_handle_input(ui, OK_ONE, false);
    assert(ui->host_patch_save_to_sd == true);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("05g-host-patch-save-on", &canvas);

    /* Restore demo state for remaining interactive navigation checks */
    online_ui_load_demo_state(ui);

    /* Interactive navigation checks: 3-tab Scanline Lounge (ROOMS -> CHAT -> ONLINE -> ROOMS) */
    ui->popup = ONLINE_POPUP_NONE;
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ROOMS;
    online_ui_handle_input(ui, OK_DOWN, false);
    assert(ui->room_sel == 1);
    online_ui_handle_input(ui, OK_TABR, false);
    assert(ui->tab == ONLINE_TAB_CHAT);
    online_ui_handle_input(ui, OK_TABR, false);
    assert(ui->tab == ONLINE_TAB_ONLINE);
    online_ui_handle_input(ui, OK_TABR, false);
    assert(ui->tab == ONLINE_TAB_ROOMS);

    /* Open Tag Setup from ONLINE via '-' and type/delete a letter */
    ui->tab = ONLINE_TAB_ONLINE;
    online_ui_handle_input(ui, OK_MINUS, false);
    assert(ui->tab == ONLINE_TAB_PROFILE && ui->screen == ONLINE_SCR_TAG_SETUP);
    ui->grid_r = 0; ui->grid_c = 0; /* 'A' */
    online_ui_handle_input(ui, OK_A, false);
    assert(strcmp(ui->edit_tag, "JOELA") == 0);
    online_ui_handle_input(ui, OK_MINUS, false);
    assert(strcmp(ui->edit_tag, "JOEL") == 0);

    online_ui_free(ui);
    free(ui);
    puts("[PASS] All 4 Online CRT screens, tabs & popups passed strict 16px overscan + input tests");
}

static int g_hack_filter_count;
static int g_hack_filter_saw_smb;
static int g_hack_filter_saw_contra;
static int g_hack_filter_saw_hack_title;
static int g_hack_filter_saw_bad;

static int hack_filter_visitor(const char *path, const char *title)
{
    (void)title;
    g_hack_filter_count++;
    if (strstr(path, "Super Mario Bros. (World).nes")) g_hack_filter_saw_smb++;
    if (strstr(path, "Contra (USA).nes")) g_hack_filter_saw_contra++;
    if (strstr(path, "Hack & Slash (USA).nes")) g_hack_filter_saw_hack_title++;
    if (strstr(path, "[hack]") || strstr(path, "(Hack") || strstr(path, "[h1]") || strstr(path, "[Romhack]"))
        g_hack_filter_saw_bad++;
    return 1;
}

static void test_stage6_clean_library_mods_and_popups(void)
{
    /* 1. [hack] / (Hack) / [Romhack] / [h1] filename filter unit checks */
    assert(!rom_is_hack_filename("Super Mario Bros. (World).nes"));
    assert(!rom_is_hack_filename("Contra (USA) [!].nes"));
    assert(!rom_is_hack_filename("Mother (Japan) [T+Eng1.0].nes"));
    assert(!rom_is_hack_filename("Hack & Slash (USA).nes"));
    assert(!rom_is_hack_filename("My Custom Dump.nes"));
    assert(rom_is_hack_filename("Super Mario Bros. (World) [hack].nes"));
    assert(rom_is_hack_filename("Super Mario Bros. (Hack).nes"));
    assert(rom_is_hack_filename("Super Mario Bros. (USA) (Hack, 2P Co-op).nes"));
    assert(rom_is_hack_filename("Contra [Hack v1.2].zip"));
    assert(rom_is_hack_filename("Contra (USA) [Romhack].nes"));
    assert(rom_is_hack_filename("Super Mario Bros. (World) [h1].nes"));
    assert(rom_is_hack_filename("Super Mario Bros. (World) [hM04].nes"));
    assert(rom_is_hack_filename("sd:/fceugx/roms/NES/Contra (USA) (Hack).nes"));

    /* Live scan_roms(NES, 0, ...) hides hack clutter without hash-locking official titles */
    mkdir("sd:/fceugx", 0777);
    mkdir("sd:/fceugx/roms", 0777);
    mkdir("sd:/fceugx/roms/NES", 0777);
    mkdir("sd:/fceugx/roms/NES/Translations", 0777);
    uint8_t base_rom[256];
    memset(base_rom, 0, sizeof base_rom);
    memcpy(base_rom, "NES\x1a\x01\x01\x01\x00", 8);
    for (size_t i = 16; i < sizeof base_rom; i++) base_rom[i] = (uint8_t)((i * 29 + 3) & 0xff);

    const char *nes_files[] = {
        "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
        "sd:/fceugx/roms/NES/Contra (USA).nes",
        "sd:/fceugx/roms/NES/Hack & Slash (USA).nes",
        "sd:/fceugx/roms/NES/Super Mario Bros. (World) [hack].nes",
        "sd:/fceugx/roms/NES/Contra (USA) (Hack, 30 Lives).nes",
        "sd:/fceugx/roms/NES/Super Mario Bros. (World) [h1].nes",
        "sd:/fceugx/roms/NES/Contra (USA) [Romhack].nes",
        "sd:/fceugx/roms/NES/Translations/Legacy Trans.nes",
    };
    for (size_t i = 0; i < sizeof(nes_files) / sizeof(nes_files[0]); i++) {
        FILE *f = fopen(nes_files[i], "wb");
        assert(f != NULL);
        assert(fwrite(base_rom, 1, sizeof base_rom, f) == sizeof base_rom);
        fclose(f);
    }

    assert(folder_name(NES, 1) == NULL);
    assert(folder_name(FDS, 1) == NULL);
    assert(folder_name(GBC, 1) == NULL);
    assert(scan_roms(NES, 1, hack_filter_visitor) == -1);
    g_hack_filter_count = g_hack_filter_saw_smb = g_hack_filter_saw_contra =
        g_hack_filter_saw_hack_title = g_hack_filter_saw_bad = 0;
    assert(scan_roms(NES, 0, hack_filter_visitor) == 0);
    assert(g_hack_filter_count == 3);
    assert(g_hack_filter_saw_smb == 1);
    assert(g_hack_filter_saw_contra == 1);
    assert(g_hack_filter_saw_hack_title == 1);
    assert(g_hack_filter_saw_bad == 0);
    puts("[PASS] Clean library hides [hack]/(Hack)/[Romhack]/[h1] clutter without No-Intro lockout");

    /* 2. Per-game patch discovery & matching (subfolder + prefix + Browse All) */
    const uint8_t ips_coop[] = {
        'P','A','T','C','H',
        0x00, 0x00, 0x10, 0x00, 0x04, 0xca, 0xfe, 0xba, 0xbe,
        'E','O','F'
    };
    uint8_t target_rom[256];
    memcpy(target_rom, base_rom, sizeof base_rom);
    target_rom[16] = 0xaa; target_rom[17] = 0xbb; target_rom[18] = 0xcc; target_rom[19] = 0xdd;
    memcpy(target_rom + 36, target_rom + 16, 8);
    target_rom[90] ^= 0xff;
    uint8_t bps_pal[512];
    size_t bps_pal_len = build_synthetic_bps(base_rom, sizeof base_rom,
                                             target_rom, sizeof target_rom, bps_pal);

    mkdir("sd:/patches/nes/Super Mario Bros", 0777);
    mkdir("sd:/patches/nes/Super Mario Bros 2", 0777);
    assert(online_patch_write_file("sd:/patches/nes/Super Mario Bros/2P Co-op Test.ips",
                                   ips_coop, sizeof ips_coop));
    assert(online_patch_write_file("sd:/patches/nes/Super Mario Bros [Palette Fix].bps",
                                   bps_pal, bps_pal_len));
    assert(online_patch_write_file("sd:/patches/nes/Super Mario Bros 2/Sequel Only.ips",
                                   ips_coop, sizeof ips_coop));
    assert(online_patch_write_file("sd:/patches/nes/Contra [Fast Fire].ips",
                                   ips_coop, sizeof ips_coop));

    online_patch_index_t pidx;
    online_patch_index_init(&pidx);
    int total_nes_patches = online_patch_index_scan_system(&pidx, NES);
    assert(total_nes_patches >= 4);

    int matched[ONLINE_MAX_PATCHES];
    int n_smb = online_patch_filter_for_game(
        &pidx, "Super Mario Bros.",
        "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
        matched, ONLINE_MAX_PATCHES);
    assert(n_smb == 2); /* Subfolder + prefix ONLY; excludes SMB2, Contra, and unrelated Stage 5 files */

    bool saw_folder = false, saw_prefix = false;
    for (int i = 0; i < n_smb; i++) {
        char mname[64];
        online_patch_match_kind_t mk = online_patch_match_game(
            &pidx.items[matched[i]], "Super Mario Bros.",
            "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
            mname, sizeof mname);
        if (mk == ONLINE_PATCH_MATCH_FOLDER && !strcmp(mname, "2P Co-op Test")) saw_folder = true;
        if (mk == ONLINE_PATCH_MATCH_PREFIX && !strcmp(mname, "Palette Fix")) saw_prefix = true;
    }
    assert(saw_folder && saw_prefix);

    /* 3. Offline soft-patch launch handoff (never modifies stock ROM on SD!) */
    char orig_sha[65], after_sha[65], out_base_sha[65], out_patch_sha[65], out_patched_sha[65];
    assert(online_rom_hash_file("sd:/fceugx/roms/NES/Super Mario Bros. (World).nes", orig_sha, NULL));

    /* Plant a stale netplay.cfg to prove offline mod launch removes it */
    FILE *stale = fopen(ONLINE_HANDOFF_FILE, "wb");
    assert(stale != NULL);
    fputs("netplay = 1\n", stale);
    fclose(stale);

    command_t mod_cmd;
    char cached_rom[ROM_PATH], err[64];
    assert(online_patch_prepare_offline_launch(
        NES,
        "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
        "sd:/patches/nes/Super Mario Bros/2P Co-op Test.ips",
        "Super Mario Bros.", "2P Co-op Test",
        &mod_cmd, cached_rom, out_base_sha, out_patch_sha, out_patched_sha, err));
    assert(mod_cmd.count == 3);
    assert(strcmp(mod_cmd.bytes, "sd:/apps/fceugx/boot.dol") == 0);
    assert(strstr(cached_rom, "sd:/menu240/modcache/nes/") == cached_rom);
    assert(strcmp(out_base_sha, orig_sha) == 0);
    assert(strcmp(out_patched_sha, orig_sha) != 0);
    /* Verify stale netplay.cfg was cleared */
    struct stat st;
    assert(stat(ONLINE_HANDOFF_FILE, &st) != 0);
    /* Verify cached ROM contains patched bytes */
    uint8_t *chk_buf = NULL;
    size_t chk_len = 0;
    assert(online_rom_read_bytes(cached_rom, &chk_buf, &chk_len));
    assert(chk_len == sizeof base_rom);
    assert(chk_buf[16] == 0xca && chk_buf[17] == 0xfe && chk_buf[18] == 0xba && chk_buf[19] == 0xbe);
    free(chk_buf);
    /* Verify original stock ROM is byte-for-byte untouched */
    assert(online_rom_hash_file("sd:/fceugx/roms/NES/Super Mario Bros. (World).nes", after_sha, NULL));
    assert(strcmp(after_sha, orig_sha) == 0);

    /* Also verify offline BPS soft-patch on SNES -> wired-in snes9xgx only */
    mkdir("sd:/snes9xgx", 0777);
    mkdir("sd:/snes9xgx/roms", 0777);
    mkdir("sd:/patches/snes", 0777);
    FILE *sf = fopen("sd:/snes9xgx/roms/Super Metroid (USA).sfc", "wb");
    assert(sf && fwrite(base_rom, 1, sizeof base_rom, sf) == sizeof base_rom);
    fclose(sf);
    assert(online_patch_write_file("sd:/patches/snes/Super Metroid [Palette Fix].bps",
                                   bps_pal, bps_pal_len));
    assert(online_patch_prepare_offline_launch(
        SNES,
        "sd:/snes9xgx/roms/Super Metroid (USA).sfc",
        "sd:/patches/snes/Super Metroid [Palette Fix].bps",
        "Super Metroid", "Palette Fix",
        &mod_cmd, cached_rom, NULL, NULL, NULL, err));
    assert(strcmp(mod_cmd.bytes, "sd:/apps/snes9xgx/boot.dol") == 0);
    assert(strstr(cached_rom, "sd:/menu240/modcache/snes/") == cached_rom);

    puts("[PASS] Per-game subfolder+prefix matching & offline soft-patch launch (stock ROM untouched)");

    /* 4. Game Action Popup & Mods Picker navigation + 16px overscan (Horizontal + TATE) */
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    game_popup_t gp;
    game_popup_init(&gp, NES, "Super Mario Bros.",
                    "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
                    "nes  NINTENDO (NES)", true);
    assert(gp.has_mods && gp.has_online);
    assert(gp.action_count == 4);
    assert(gp.actions[0] == GAME_ACT_PLAY);
    assert(gp.actions[1] == GAME_ACT_MODS);
    assert(gp.actions[2] == GAME_ACT_PLAY_ONLINE);
    assert(gp.actions[3] == GAME_ACT_BACK);
    assert(gp.matched_count == 2);

    /* Horizontal Game Action Popup overscan check */
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-game-action-nes", &canvas);

    /* Navigate DOWN to MODS (2) and press A -> opens Mods Picker */
    game_popup_handle_input(&gp, OK_DOWN);
    assert(gp.action_sel == 1);
    game_popup_handle_input(&gp, OK_A);
    assert(gp.view == GAME_POPUP_VIEW_MODS && !gp.browse_all);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-mods-picker-match", &canvas);

    /* Navigate to BROWSE ALL PATCHES row (index 2) and press A */
    game_popup_handle_input(&gp, OK_DOWN);
    game_popup_handle_input(&gp, OK_DOWN);
    assert(gp.mod_sel == 2);
    game_popup_handle_input(&gp, OK_A);
    assert(gp.browse_all == true && gp.mod_sel == 0);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-mods-picker-all", &canvas);

    /* Press B to return to matched view, then press + to host mod online */
    game_popup_handle_input(&gp, OK_B);
    assert(gp.browse_all == false);
    game_popup_handle_input(&gp, OK_PLUS);
    assert(gp.result == GAME_POPUP_RES_HOST_MOD);
    assert(strstr(gp.chosen_patch_path, "sd:/patches/nes/") == gp.chosen_patch_path);

    /* Verify online_ui_open_host_for_rom_and_patch pre-selects exact ROM & patch */
    online_ui_t *oui = calloc(1, sizeof *oui);
    assert(oui != NULL);
    online_ui_init(oui, true, "USB PAD");
    online_ui_open_host_for_rom_and_patch(oui, gp.rom_path, gp.chosen_patch_path);
    assert(oui->popup == ONLINE_POPUP_HOST);
    assert(oui->host_patch_idx >= 0 &&
           strcmp(oui->patches.items[oui->host_patch_idx].path, gp.chosen_patch_path) == 0);
    online_ui_free(oui);
    free(oui);

    /* Reset result and pick mod offline via A */
    gp.result = GAME_POPUP_RES_OPEN;
    game_popup_handle_input(&gp, OK_A);
    assert(gp.result == GAME_POPUP_RES_PLAY_MOD);
    game_popup_free(&gp);

    /* SNES popup & Mods Picker now enable PLAY ONLINE (4 actions: PLAY, MODS, PLAY ONLINE, BACK) */
    game_popup_init(&gp, SNES, "Chrono Trigger",
                    "sd:/snes9xgx/roms/Chrono Trigger (USA).sfc",
                    "sfc  SUPER NINTENDO", true);
    assert(gp.has_mods && gp.has_online && gp.action_count == 4);
    assert(gp.actions[0] == GAME_ACT_PLAY);
    assert(gp.actions[1] == GAME_ACT_MODS);
    assert(gp.actions[2] == GAME_ACT_PLAY_ONLINE);
    assert(gp.actions[3] == GAME_ACT_BACK);
    assert(gp.matched_count == 0);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-game-action-snes", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-mods-picker-empty", &canvas);
    game_popup_free(&gp);

    /* Non-online patchable system (Game Boy Advance) still gets 3 actions: PLAY, MODS, BACK */
    game_popup_init(&gp, GBA, "Metroid Fusion",
                    "sd:/vbagx/roms/GBA/Metroid Fusion (USA).gba",
                    "gba  GAME BOY ADVANCE", false);
    assert(gp.has_mods && !gp.has_online && gp.action_count == 3);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-game-action-gba", &canvas);
    game_popup_free(&gp);

    /* TATE (rot90 = true) safe area verification for BOTH Game Action & Mods Picker */
    online_canvas_init(&canvas, fb, true);
    canvas.rot90 = true;

    game_popup_init(&gp, ARCADE_TATE, "DoDonPachi",
                    "sd:/roms/arcade/TATE/classic/ddonpach.zip",
                    "zip  classic", false);
    assert(!gp.has_mods && gp.has_online && gp.action_count == 3);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-tate-action-3row", &canvas);
    game_popup_free(&gp);

    /* Stress test 4-row action popup + populated mods picker in TATE mode */
    game_popup_init(&gp, NES, "Super Mario Bros.",
                    "sd:/fceugx/roms/NES/Super Mario Bros. (World).nes",
                    "nes  NINTENDO (NES)", true);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-tate-action-4row", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("s6-tate-mods-picker", &canvas);
    game_popup_free(&gp);

    online_patch_index_free(&pidx);
    puts("[PASS] Stage 6 Game Action Popup & Mods Picker (Horizontal + TATE) passed all tests");
}

static void test_snes_stage1_roms_patches_handoff_and_ui(void)
{
    /* 1. Auto-created sd:/patches/snes/ & canonical 512-byte copier header stripping */
    online_patch_ensure_dirs();
    struct stat st;
    assert(stat("sd:/patches/snes", &st) == 0 && S_ISDIR(st.st_mode));

    assert(!online_snes_has_copier_header(256));
    assert(!online_snes_has_copier_header(8192));
    assert(online_snes_has_copier_header(8192 + 512));
    assert(online_snes_has_copier_header(524288 + 512));
    assert(!online_snes_has_copier_header(524288));

    mkdir("sd:/snes9xgx", 0777);
    mkdir("sd:/snes9xgx/roms", 0777);

    uint8_t headerless[8192];
    for (size_t i = 0; i < sizeof headerless; i++)
        headerless[i] = (uint8_t)((i * 31 + 17) & 0xff);
    uint8_t headered[8192 + 512];
    memset(headered, 0x00, 512);
    headered[0] = 0x20; headered[8] = 0xaa; headered[9] = 0xbb; /* copier header bytes */
    memcpy(headered + 512, headerless, sizeof headerless);

    FILE *f1 = fopen("sd:/snes9xgx/roms/Super Mario World (USA).sfc", "wb");
    assert(f1 && fwrite(headerless, 1, sizeof headerless, f1) == sizeof headerless);
    fclose(f1);

    FILE *f2 = fopen("sd:/snes9xgx/roms/Super Mario World (USA).smc", "wb");
    assert(f2 && fwrite(headered, 1, sizeof headered, f2) == sizeof headered);
    fclose(f2);

    write_minimal_zip_deflate("sd:/snes9xgx/roms/Super Mario World (USA).zip",
                              "Super Mario World (USA).smc", headered, sizeof headered);

    /* .sfc (headerless), .smc (512B copier header), and .zip(.smc) MUST produce identical SHA-256! */
    char sha_sfc[65], sha_smc[65], sha_zip[65];
    uint32_t sz_sfc = 0, sz_smc = 0, sz_zip = 0;
    assert(online_rom_hash_file_for_core(SNES, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", sha_sfc, &sz_sfc));
    assert(online_rom_hash_file_for_core(SNES, "sd:/snes9xgx/roms/Super Mario World (USA).smc", sha_smc, &sz_smc));
    assert(online_rom_hash_file_for_core(SNES, "sd:/snes9xgx/roms/Super Mario World (USA).zip", sha_zip, &sz_zip));
    assert(sz_sfc == 8192 && sz_smc == 8192 && sz_zip == 8192);
    assert(strcmp(sha_sfc, sha_smc) == 0);
    assert(strcmp(sha_sfc, sha_zip) == 0);

    /* 2. Per-game SNES patches in sd:/patches/snes/ (subfolder + bracket prefix) */
    const uint8_t snes_ips[] = {
        'P','A','T','C','H',
        0x00, 0x00, 0x20, 0x00, 0x04, 0xde, 0xad, 0xc0, 0xde,
        'E','O','F'
    };
    uint8_t snes_target[8192];
    memcpy(snes_target, headerless, sizeof headerless);
    snes_target[16] = 0x11; snes_target[17] = 0x22; snes_target[18] = 0x33; snes_target[19] = 0x44;
    memcpy(snes_target + 36, snes_target + 16, 8);
    snes_target[500] ^= 0xff;
    uint8_t snes_bps[8600];
    size_t snes_bps_len = build_synthetic_bps(headerless, sizeof headerless,
                                              snes_target, sizeof snes_target, snes_bps);

    mkdir("sd:/patches/snes/Super Mario World", 0777);
    assert(online_patch_write_file("sd:/patches/snes/Super Mario World/2P Co-op.ips",
                                   snes_ips, sizeof snes_ips));
    assert(online_patch_write_file("sd:/patches/snes/Super Mario World [Palette Fix].bps",
                                   snes_bps, snes_bps_len));

    /* Soft-patching both .sfc and copier-headered .smc yields identical base & patched SHA-256! */
    char b_sfc[65], p_sfc[65], b_smc[65], p_smc[65];
    assert(online_patch_compute_hashes_for_core(SNES,
                                                "sd:/snes9xgx/roms/Super Mario World (USA).sfc",
                                                "sd:/patches/snes/Super Mario World [Palette Fix].bps",
                                                b_sfc, NULL, p_sfc, NULL));
    assert(online_patch_compute_hashes_for_core(SNES,
                                                "sd:/snes9xgx/roms/Super Mario World (USA).smc",
                                                "sd:/patches/snes/Super Mario World [Palette Fix].bps",
                                                b_smc, NULL, p_smc, NULL));
    assert(strcmp(b_sfc, sha_sfc) == 0 && strcmp(b_smc, sha_sfc) == 0);
    assert(strcmp(p_sfc, p_smc) == 0 && strcmp(p_sfc, sha_sfc) != 0);

    online_patch_index_t spidx;
    online_patch_index_init(&spidx);
    assert(online_patch_index_scan_snes(&spidx) >= 2);
    int smatched[ONLINE_MAX_PATCHES];
    assert(online_patch_filter_for_game(&spidx, "Super Mario World",
                                        "sd:/snes9xgx/roms/Super Mario World (USA).sfc",
                                        smatched, ONLINE_MAX_PATCHES) == 2);
    online_patch_index_free(&spidx);

    /* 3. SNES9XGX argv + netplay.cfg handoff (strictly wired-in SNES9XGX only) */
    online_launch_t ln;
    memset(&ln, 0, sizeof ln);
    ln.session_id = 0x11223344u;
    strcpy(ln.udp_token, "fedcba9876543210fedcba9876543210");
    ln.slot = 0;
    strcpy(ln.role, "host");
    strcpy(ln.room_code, "S7M4");
    strcpy(ln.seed, "cafebabe");
    strcpy(ln.rom_sha256, sha_sfc);
    strcpy(ln.system, "snes");
    strcpy(ln.engine, "snes9xgx");
    ln.input_bytes = 2;
    strcpy(ln.video_timing, "ntsc");
    ln.delay = 2;
    strcpy(ln.mode, "lockstep");
    strcpy(ln.relay_host, "127.0.0.1");
    ln.relay_udp_port = 4242;
    strcpy(ln.title, "Super Mario World");

    command_t cmd;
    assert(online_build_snes9xgx_command(&cmd, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));
    assert(cmd.count == 15);
    assert(strcmp(cmd.bytes, "sd:/apps/snes9xgx/boot.dol") == 0);
    assert(online_build_netplay_command(&cmd, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));
    assert(strcmp(cmd.bytes, "sd:/apps/snes9xgx/boot.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));

    /* Modded SNES9XGX handoff */
    ln.is_modded = true;
    strcpy(ln.base_rom_sha256, sha_sfc);
    strcpy(ln.rom_sha256, p_sfc);
    strcpy(ln.patch_sha256, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(ln.patch_path, "sd:/menu240/netplay_temp.bps");
    strcpy(ln.patch_name, "Palette Fix.bps");
    ln.patch_is_temp = true;
    assert(online_build_snes9xgx_command(&cmd, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));
    assert(cmd.count == 19);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));

    /* Strictly reject any non-wired SNES emulator */
    strcpy(ln.engine, "bsnes");
    assert(!online_build_snes9xgx_command(&cmd, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));
    assert(!online_build_netplay_command(&cmd, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));
    assert(!online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/snes9xgx/roms/Super Mario World (USA).sfc", &ln, "127.0.0.1"));

    /* 4. SNES Online Lobby ([SNES] badge, ALL|NES|SNES filter), Waiting Room, Host Popup & Game Action overscan */
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, true, "USB PAD");
    assert(ui->snes_patches.count >= 2);
    online_ui_load_demo_snes_state(ui, "snes-lobbies");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-01-lobbies-all", &canvas);

    /* Cycle system filter ALL -> NES -> SNES via OK_TWO */
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_NES);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-01b-lobbies-nes", &canvas);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_SNES);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-01c-lobbies-snes", &canvas);

    /* SNES Waiting Room */
    online_ui_load_demo_snes_state(ui, "snes-waiting");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-02-waiting-room", &canvas);

    /* SNES Host Room & Patch Picker popups */
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->popup = ONLINE_POPUP_HOST;
    ui->host_rom_idx = 0; /* Super Mario World (SNES) */
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-03-host-popup", &canvas);

    ui->popup = ONLINE_POPUP_PATCH_PICKER;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("snes-04-patch-picker", &canvas);

    online_ui_free(ui);
    free(ui);

    /* SNES Game Action Popup (4 actions incl. PLAY ONLINE) + Mods Picker (2 matches) in Horizontal & TATE */
    game_popup_t gp;
    game_popup_init(&gp, SNES, "Super Mario World",
                    "sd:/snes9xgx/roms/Super Mario World (USA).sfc",
                    "sfc  SUPER NINTENDO", true);
    assert(gp.has_mods && gp.has_online && gp.action_count == 4 && gp.matched_count == 2);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("snes-05-game-action", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("snes-06-mods-picker", &canvas);

    canvas.rot90 = true;
    gp.view = GAME_POPUP_VIEW_ACTIONS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("snes-07-tate-action", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("snes-08-tate-mods", &canvas);
    game_popup_free(&gp);

    puts("[PASS] SNES Stage 1 ROM hashing (512B header strip), sd:/patches/snes/, SNES9XGX handoff & 240p UI");
}

static void encode_smd_interleaved(const uint8_t *linear, size_t len, uint8_t *smd_out)
{
    /* 512-byte SMD copier header (size in 16KB blocks at [0], magic 0xAA/0xBB at [8..9]) */
    memset(smd_out, 0, 512);
    smd_out[0] = (uint8_t)(len / 0x4000u);
    smd_out[1] = 0x03;
    smd_out[8] = 0xaa;
    smd_out[9] = 0xbb;
    size_t blocks = len / 0x4000u;
    for (size_t b = 0; b < blocks; b++) {
        const uint8_t *src = linear + (b * 0x4000u);
        uint8_t *dst = smd_out + 512u + (b * 0x4000u);
        for (size_t i = 0; i < 0x2000u; i++) {
            dst[0x2000u + i] = src[i * 2u + 0u];
            dst[i]           = src[i * 2u + 1u];
        }
    }
}

static void test_genesis_stage1_roms_patches_handoff_and_ui(void)
{
    /* 1. Genesis canonical ROM SHA-256 parity across .md, .gen, .bin, interleaved .smd, and .zip */
    mkdir("sd:/genplus", 0777);
    mkdir("sd:/genplus/roms", 0777);
    online_patch_ensure_dirs();
    struct stat st;
    assert(stat("sd:/patches/genesis", &st) == 0 && S_ISDIR(st.st_mode));

    uint8_t linear[16384];
    for (size_t i = 0; i < sizeof linear; i++) linear[i] = (uint8_t)((i * 29u + 7u) & 0xffu);
    memcpy(linear + 0x100, "SEGA GENESIS    ", 16);

    uint8_t smd[512 + 16384];
    encode_smd_interleaved(linear, sizeof linear, smd);
    assert(online_genesis_has_smd_header(smd, sizeof smd));
    assert(!online_genesis_has_smd_header(linear, sizeof linear));

    /* Byte-swapped 16-bit dump ("ESAGG NESESI" at 0x100) */
    uint8_t swapped[16384];
    for (size_t i = 0; i < sizeof linear; i += 2) {
        swapped[i]     = linear[i + 1];
        swapped[i + 1] = linear[i];
    }

    FILE *f = fopen("sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", "wb");
    assert(f && fwrite(linear, 1, sizeof linear, f) == sizeof linear && fclose(f) == 0);
    f = fopen("sd:/genplus/roms/Sonic The Hedgehog 2 (World).gen", "wb");
    assert(f && fwrite(linear, 1, sizeof linear, f) == sizeof linear && fclose(f) == 0);
    f = fopen("sd:/genplus/roms/Sonic The Hedgehog 2 (World).bin", "wb");
    assert(f && fwrite(swapped, 1, sizeof swapped, f) == sizeof swapped && fclose(f) == 0);
    f = fopen("sd:/genplus/roms/Sonic The Hedgehog 2 (World).smd", "wb");
    assert(f && fwrite(smd, 1, sizeof smd, f) == sizeof smd && fclose(f) == 0);
    write_minimal_zip_deflate("sd:/genplus/roms/Sonic The Hedgehog 2 (World).zip",
                              "Sonic The Hedgehog 2 (World).smd", smd, sizeof smd);

    char sha_md[65], sha_gen[65], sha_bin[65], sha_smd[65], sha_zip[65];
    uint32_t sz_md = 0, sz_gen = 0, sz_bin = 0, sz_smd = 0, sz_zip = 0;
    assert(online_rom_hash_file_for_core(GENESIS, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", sha_md, &sz_md));
    assert(online_rom_hash_file_for_core(GENESIS, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).gen", sha_gen, &sz_gen));
    assert(online_rom_hash_file_for_core(GENESIS, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).bin", sha_bin, &sz_bin));
    assert(online_rom_hash_file_for_core(GENESIS, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).smd", sha_smd, &sz_smd));
    assert(online_rom_hash_file_for_core(GENESIS, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).zip", sha_zip, &sz_zip));
    assert(sz_md == 16384 && sz_gen == 16384 && sz_bin == 16384 && sz_smd == 16384 && sz_zip == 16384);
    assert(strcmp(sha_md, sha_gen) == 0);
    assert(strcmp(sha_md, sha_bin) == 0);
    assert(strcmp(sha_md, sha_smd) == 0);
    assert(strcmp(sha_md, sha_zip) == 0);

    /* 2. Per-game Genesis patches in sd:/patches/genesis/ (subfolder + bracket prefix) */
    const uint8_t gen_ips[] = {
        'P','A','T','C','H',
        0x00, 0x02, 0x00, 0x00, 0x04, 0x5e, 0x6a, 0x16, 0xbe,
        'E','O','F'
    };
    uint8_t gen_target[16384];
    memcpy(gen_target, linear, sizeof linear);
    gen_target[16] = 0x5e; gen_target[17] = 0x6a; gen_target[18] = 0x16; gen_target[19] = 0xbe;
    memcpy(gen_target + 36, gen_target + 16, 8);
    gen_target[0x240] = 0xaa; gen_target[0x241] = 0xbb; gen_target[0x242] = 0xcc; gen_target[0x243] = 0xdd;
    uint8_t gen_bps[17000];
    size_t gen_bps_len = build_synthetic_bps(linear, sizeof linear,
                                             gen_target, sizeof gen_target, gen_bps);

    mkdir("sd:/patches/genesis/Sonic The Hedgehog 2", 0777);
    assert(online_patch_write_file("sd:/patches/genesis/Sonic The Hedgehog 2/2P Co-op.ips",
                                   gen_ips, sizeof gen_ips));
    assert(online_patch_write_file("sd:/patches/genesis/Sonic The Hedgehog 2 [Spin Dash Fix].bps",
                                   gen_bps, gen_bps_len));

    /* Soft-patching linear .md AND interleaved .smd yields identical base & patched SHA-256! */
    char b_md[65], p_md[65], b_smd[65], p_smd[65];
    assert(online_patch_compute_hashes_for_core(GENESIS,
                                                "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md",
                                                "sd:/patches/genesis/Sonic The Hedgehog 2 [Spin Dash Fix].bps",
                                                b_md, NULL, p_md, NULL));
    assert(online_patch_compute_hashes_for_core(GENESIS,
                                                "sd:/genplus/roms/Sonic The Hedgehog 2 (World).smd",
                                                "sd:/patches/genesis/Sonic The Hedgehog 2 [Spin Dash Fix].bps",
                                                b_smd, NULL, p_smd, NULL));
    assert(strcmp(b_md, sha_md) == 0 && strcmp(b_smd, sha_md) == 0);
    assert(strcmp(p_md, p_smd) == 0 && strcmp(p_md, sha_md) != 0);

    online_patch_index_t gpidx;
    online_patch_index_init(&gpidx);
    assert(online_patch_index_scan_genesis(&gpidx) >= 2);
    int gmatched[ONLINE_MAX_PATCHES];
    assert(online_patch_filter_for_game(&gpidx, "Sonic The Hedgehog 2",
                                        "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md",
                                        gmatched, ONLINE_MAX_PATCHES) == 2);
    online_patch_index_free(&gpidx);

    /* Offline soft-patch of .smd writes canonical linear .md into modcache/genesis/ */
    command_t off_cmd;
    char cached_rom[ROM_PATH];
    assert(online_patch_prepare_offline_launch(GENESIS,
                                               "sd:/genplus/roms/Sonic The Hedgehog 2 (World).smd",
                                               "sd:/patches/genesis/Sonic The Hedgehog 2/2P Co-op.ips",
                                               "Sonic The Hedgehog 2", "2P Co-op",
                                               &off_cmd, cached_rom, NULL, NULL, NULL, NULL));
    assert(strcmp(off_cmd.bytes, "sd:/apps/genplus-gx/boot.dol") == 0);
    assert(strstr(cached_rom, ".md") != NULL);

    /* 3. GenPlusGX argv + netplay.cfg handoff (strictly wired-in Genesis Plus GX only) */
    online_launch_t ln;
    memset(&ln, 0, sizeof ln);
    ln.session_id = 0x55667788u;
    strcpy(ln.udp_token, "0123456789abcdef0123456789abcdef");
    ln.slot = 0;
    strcpy(ln.role, "host");
    strcpy(ln.room_code, "G2S9");
    strcpy(ln.seed, "5e6a16be");
    strcpy(ln.rom_sha256, sha_md);
    strcpy(ln.system, "genesis");
    strcpy(ln.engine, "genplus-gx");
    ln.input_bytes = 2;
    strcpy(ln.video_timing, "ntsc");
    ln.delay = 2;
    strcpy(ln.mode, "lockstep");
    strcpy(ln.relay_host, "127.0.0.1");
    ln.relay_udp_port = 4242;
    strcpy(ln.title, "Sonic The Hedgehog 2");

    command_t cmd;
    assert(online_build_genplusgx_command(&cmd, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));
    assert(cmd.count == 15);
    assert(strcmp(cmd.bytes, "sd:/apps/genplus-gx/boot.dol") == 0);
    /* Verify Genesis Plus GX argv[1] retains trailing slash */
    const char *argv1 = cmd.bytes + strlen(cmd.bytes) + 1;
    assert(strcmp(argv1, "sd:/genplus/roms/") == 0);
    assert(online_build_netplay_command(&cmd, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));
    assert(strcmp(cmd.bytes, "sd:/apps/genplus-gx/boot.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));

    /* Modded GenPlusGX handoff */
    ln.is_modded = true;
    strcpy(ln.base_rom_sha256, sha_md);
    strcpy(ln.rom_sha256, p_md);
    strcpy(ln.patch_sha256, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    strcpy(ln.patch_path, "sd:/menu240/netplay_temp.bps");
    strcpy(ln.patch_name, "Spin Dash Fix.bps");
    ln.patch_is_temp = true;
    assert(online_build_genplusgx_command(&cmd, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));
    assert(cmd.count == 19);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));

    /* Strictly reject any non-wired Genesis emulator */
    strcpy(ln.engine, "picodrive");
    assert(!online_build_genplusgx_command(&cmd, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));
    assert(!online_build_netplay_command(&cmd, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));
    assert(!online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md", &ln, "127.0.0.1"));

    /* 4. Genesis Online Lobby ([GEN] badge, ALL|NES|SNES|GEN filter), Waiting Room, Host Popup & Game Action overscan */
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, true, "USB PAD");
    assert(ui->genesis_patches.count >= 2);
    online_ui_load_demo_genesis_state(ui, "genesis-lobbies");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-01-lobbies-all", &canvas);

    /* Cycle dynamic system filter: demo has NES, SNES, GEN (0 ARC, never TATE) -> ALL -> NES -> SNES -> GEN -> ALL */
    int gpills[ONLINE_SYS_COUNT];
    int gnpills = online_ui_build_dynamic_pills(ui, gpills);
    assert(gnpills == 4);
    assert(gpills[0] == ONLINE_SYS_ALL && gpills[1] == ONLINE_SYS_NES &&
           gpills[2] == ONLINE_SYS_SNES && gpills[3] == ONLINE_SYS_GENESIS);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_NES);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-01b-lobbies-nes", &canvas);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_SNES);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-01c-lobbies-snes", &canvas);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_GENESIS);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-01d-lobbies-gen", &canvas);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_ALL);

    /* Genesis Waiting Room */
    online_ui_load_demo_genesis_state(ui, "genesis-waiting");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-02-waiting-room", &canvas);

    /* Genesis Host Room & Patch Picker popups */
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->popup = ONLINE_POPUP_HOST;
    ui->host_rom_idx = 0; /* Sonic The Hedgehog 2 (Genesis) */
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-03-host-popup", &canvas);

    ui->popup = ONLINE_POPUP_PATCH_PICKER;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("gen-04-patch-picker", &canvas);

    online_ui_free(ui);
    free(ui);

    /* Genesis Game Action Popup (4 actions incl. PLAY ONLINE) + Mods Picker (2 matches) in Horizontal & TATE */
    game_popup_t gp;
    game_popup_init(&gp, GENESIS, "Sonic The Hedgehog 2",
                    "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md",
                    "md  SEGA GENESIS", true);
    assert(gp.has_mods && gp.has_online && gp.action_count == 4 && gp.matched_count == 2);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("gen-05-game-action", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("gen-06-mods-picker", &canvas);

    canvas.rot90 = true;
    gp.view = GAME_POPUP_VIEW_ACTIONS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("gen-07-tate-action", &canvas);
    gp.view = GAME_POPUP_VIEW_MODS;
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("gen-08-tate-mods", &canvas);
    game_popup_free(&gp);

    puts("[PASS] Genesis Stage 1 ROM hashing (.md/.gen/.bin/.smd/.zip), sd:/patches/genesis/, GenPlusGX handoff & 240p UI");
}

static bool command_contains_arg(const command_t *cmd, const char *needle)
{
    const char *p = cmd->bytes;
    for (int i = 0; i < cmd->count; i++) {
        if (!strcmp(p, needle)) return true;
        p += strlen(p) + 1;
    }
    return false;
}

static void test_arcade_tate_stage1_roms_handoff_and_ui(void)
{
    mkdir("sd:/roms", 0777);
    mkdir("sd:/roms/arcade", 0777);
    mkdir("sd:/roms/arcade/cps1", 0777);
    mkdir("sd:/roms/arcade/cps2", 0777);
    mkdir("sd:/roms/arcade/neogeo", 0777);
    mkdir("sd:/roms/arcade/classic", 0777);
    mkdir("sd:/roms/arcade/mame", 0777);
    mkdir("sd:/roms/arcade/TATE", 0777);
    mkdir("sd:/roms/arcade/TATE/cps1", 0777);
    mkdir("sd:/roms/arcade/TATE/cps2", 0777);
    mkdir("sd:/roms/arcade/TATE/neogeo", 0777);
    mkdir("sd:/roms/arcade/TATE/classic", 0777);
    mkdir("sd:/roms/arcade/TATE/mame", 0777);

    const struct {
        enum core core;
        const char *system;
        const char *engine;
        const char *orient;
        const char *rom_path;
        const char *expected_dol;
        const char *title;
    } slots[9] = {
        { ARCADE,      "arcade", "fbalpha2012_cps1",   "horizontal", "sd:/roms/arcade/cps1/ffight.zip",            "sd:/apps/retroarch-arcade/fbalpha2012_cps1_libretro_wii.dol",        "Final Fight" },
        { ARCADE,      "arcade", "fbalpha2012_cps2",   "horizontal", "sd:/roms/arcade/cps2/mvsc.zip",              "sd:/apps/retroarch-arcade/fbalpha2012_cps2_libretro_wii.dol",        "Marvel vs Capcom" },
        { ARCADE,      "arcade", "fbalpha2012_neogeo", "horizontal", "sd:/roms/arcade/neogeo/mslug.zip",           "sd:/apps/retroarch-arcade/fbalpha2012_neogeo_libretro_wii.dol",      "Metal Slug" },
        { ARCADE,      "arcade", "fbalpha2012",        "horizontal", "sd:/roms/arcade/classic/tmnt.zip",           "sd:/apps/retroarch-arcade/fbalpha2012_libretro_wii.dol",             "TMNT" },
        { ARCADE,      "arcade", "mame2003_plus",      "horizontal", "sd:/roms/arcade/mame/simpsons.zip",          "sd:/apps/retroarch-arcade/mame2003_plus_libretro_wii.dol",           "Simpsons" },
        { ARCADE_TATE, "tate",   "fbalpha2012_cps1",   "tate",       "sd:/roms/arcade/TATE/cps1/varth.zip",        "sd:/apps/retroarch-arcade-tate/fbalpha2012_cps1_libretro_wii.dol",   "Varth" },
        { ARCADE_TATE, "tate",   "fbalpha2012_cps2",   "tate",       "sd:/roms/arcade/TATE/cps2/19xx.zip",         "sd:/apps/retroarch-arcade-tate/fbalpha2012_cps2_libretro_wii.dol",   "19XX" },
        { ARCADE_TATE, "tate",   "fbalpha2012",        "tate",       "sd:/roms/arcade/TATE/classic/ddonpach.zip",  "sd:/apps/retroarch-arcade-tate/fbalpha2012_libretro_wii.dol",        "DoDonPachi" },
        { ARCADE_TATE, "tate",   "mame2003_plus",      "tate",       "sd:/roms/arcade/TATE/mame/esprade.zip",      "sd:/apps/retroarch-arcade-tate/mame2003_plus_libretro_wii.dol",      "ESP Ra.De." },
    };

    /* Write synthetic game ZIPs across all 9 slots + BIOS-only ZIPs that MUST be skipped */
    for (int i = 0; i < 9; i++) {
        uint8_t payload[64];
        for (int j = 0; j < 64; j++) payload[j] = (uint8_t)(0x30 + i * 11 + j);
        write_minimal_zip_deflate(slots[i].rom_path, "rom.bin", payload, sizeof payload);
    }
    uint8_t bios_bytes[32] = { 0xde, 0xad, 0xbe, 0xef };
    write_minimal_zip_deflate("sd:/roms/arcade/neogeo/neogeo.zip", "sp-s2.sp1", bios_bytes, sizeof bios_bytes);
    write_minimal_zip_deflate("sd:/roms/arcade/cps2/qsound.zip", "dl-1425.bin", bios_bytes, sizeof bios_bytes);
    write_minimal_zip_deflate("sd:/roms/arcade/TATE/classic/namco51.zip", "51xx.bin", bios_bytes, sizeof bios_bytes);
    write_minimal_zip_deflate("sd:/roms/arcade/TATE/neogeo/should_skip.zip", "rom.bin", bios_bytes, sizeof bios_bytes);

    assert(online_is_arcade_bios_zip("neogeo.zip"));
    assert(online_is_arcade_bios_zip("QSOUND.ZIP"));
    assert(online_is_arcade_bios_zip("sd:/roms/arcade/neogeo/neogeo.zip"));
    assert(!online_is_arcade_bios_zip("mvsc.zip"));

    /* 1. Index Horizontal Arcade (5) + TATE Arcade (4) = 9 ROMs; zero BIOS zips, zero TATE/neogeo */
    online_rom_index_t aidx;
    online_rom_index_init(&aidx);
    int n_arc = online_rom_index_scan_arcade(&aidx);
    int n_tate = online_rom_index_scan_tate(&aidx);
    assert(n_arc >= 5 && n_tate == 4 && aidx.count >= 9);

    for (int i = 0; i < aidx.count; i++) {
        assert(!online_is_arcade_bios_zip(aidx.items[i].path));
        assert(strstr(aidx.items[i].path, "TATE/neogeo") == NULL);
    }

    /* 2. Verify canonical ZIP SHA-256 + argv + netplay.cfg handoff for ALL 9 wired-in DOL slots */
    for (int i = 0; i < 9; i++) {
        char sha[65];
        uint32_t sz = 0;
        assert(online_rom_hash_file_for_core(slots[i].core, slots[i].rom_path, sha, &sz));
        assert(sz > 0);
        const online_rom_entry_t *found = online_rom_index_find_sha_for_core(&aidx, slots[i].core, sha);
        assert(found != NULL);
        assert(strcmp(found->engine, slots[i].engine) == 0);
        assert(strcmp(online_arcade_engine_for_path(slots[i].core, slots[i].rom_path), slots[i].engine) == 0);
        assert(strcmp(online_arcade_dol_for_engine(slots[i].system, slots[i].engine), slots[i].expected_dol) == 0);

        online_launch_t ln;
        memset(&ln, 0, sizeof ln);
        ln.session_id = 0x70000001u + (uint32_t)i;
        strcpy(ln.udp_token, "fedcba9876543210fedcba9876543210");
        ln.slot = (i & 1);
        strcpy(ln.role, (i & 1) ? "guest" : "host");
        strcpy(ln.room_code, "A2C9");
        strcpy(ln.seed, "a2cade01");
        strcpy(ln.rom_sha256, sha);
        strcpy(ln.system, slots[i].system);
        strcpy(ln.engine, slots[i].engine);
        strcpy(ln.orientation, slots[i].orient);
        ln.input_bytes = 2;
        strcpy(ln.video_timing, "ntsc");
        ln.delay = 2;
        strcpy(ln.mode, "lockstep");
        strcpy(ln.relay_host, "127.0.0.1");
        ln.relay_udp_port = 4242;
        strcpy(ln.title, slots[i].title);

        command_t cmd;
        assert(online_build_arcade_command(&cmd, slots[i].rom_path, &ln, "127.0.0.1"));
        assert(strcmp(cmd.bytes, slots[i].expected_dol) == 0);
        assert(cmd.count == 17);
        char eng_arg[64], ori_arg[32];
        snprintf(eng_arg, sizeof eng_arg, "--engine=%s", slots[i].engine);
        snprintf(ori_arg, sizeof ori_arg, "--orientation=%s", slots[i].orient);
        assert(command_contains_arg(&cmd, eng_arg));
        assert(command_contains_arg(&cmd, ori_arg));

        assert(online_build_netplay_command(&cmd, slots[i].rom_path, &ln, "127.0.0.1"));
        assert(strcmp(cmd.bytes, slots[i].expected_dol) == 0);

        assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, slots[i].rom_path, &ln, "127.0.0.1"));
        FILE *cf = fopen(ONLINE_HANDOFF_FILE, "rb");
        assert(cf != NULL);
        char cfg_buf[2048] = {0};
        size_t nr = fread(cfg_buf, 1, sizeof cfg_buf - 1, cf);
        fclose(cf);
        assert(nr > 0);
        char expect_ori[48], expect_eng[64], expect_dol[256];
        snprintf(expect_ori, sizeof expect_ori, "orientation = %s\n", slots[i].orient);
        snprintf(expect_eng, sizeof expect_eng, "engine = %s\n", slots[i].engine);
        snprintf(expect_dol, sizeof expect_dol, "dol_path = %s\n", slots[i].expected_dol);
        assert(strstr(cfg_buf, expect_ori) != NULL);
        assert(strstr(cfg_buf, expect_eng) != NULL);
        assert(strstr(cfg_buf, expect_dol) != NULL);
        assert(strstr(cfg_buf, "relay = 127.0.0.1:4242\n") != NULL);
    }

    /* 3. Strictly reject unwired emulators, TATE+neogeo, and folder/engine mismatches */
    online_launch_t bad_ln;
    memset(&bad_ln, 0, sizeof bad_ln);
    bad_ln.session_id = 42;
    strcpy(bad_ln.udp_token, "fedcba9876543210fedcba9876543210");
    strcpy(bad_ln.role, "host");
    strcpy(bad_ln.room_code, "BAD1");
    strcpy(bad_ln.seed, "12345678");
    strcpy(bad_ln.rom_sha256, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(bad_ln.video_timing, "ntsc");
    strcpy(bad_ln.mode, "lockstep");
    strcpy(bad_ln.relay_host, "127.0.0.1");
    bad_ln.relay_udp_port = 4242;
    command_t bad_cmd;

    strcpy(bad_ln.system, "arcade");
    strcpy(bad_ln.engine, "fbneo");
    assert(!online_build_arcade_command(&bad_cmd, "sd:/roms/arcade/cps2/mvsc.zip", &bad_ln, "127.0.0.1"));
    assert(!online_build_netplay_command(&bad_cmd, "sd:/roms/arcade/cps2/mvsc.zip", &bad_ln, "127.0.0.1"));
    assert(!online_write_handoff_cfg(ONLINE_HANDOFF_FILE, "sd:/roms/arcade/cps2/mvsc.zip", &bad_ln, "127.0.0.1"));

    strcpy(bad_ln.engine, "mame2010");
    assert(!online_build_arcade_command(&bad_cmd, "sd:/roms/arcade/mame/simpsons.zip", &bad_ln, "127.0.0.1"));

    /* Engine vs ROM folder mismatch (CPS1 engine given CPS2 zip) must fail */
    strcpy(bad_ln.engine, "fbalpha2012_cps1");
    assert(!online_build_arcade_command(&bad_cmd, "sd:/roms/arcade/cps2/mvsc.zip", &bad_ln, "127.0.0.1"));

    /* TATE + Neo Geo must fail */
    strcpy(bad_ln.system, "tate");
    strcpy(bad_ln.engine, "fbalpha2012_neogeo");
    assert(online_arcade_dol_for_engine("tate", "fbalpha2012_neogeo") == NULL);
    assert(!online_build_arcade_command(&bad_cmd, "sd:/roms/arcade/TATE/classic/ddonpach.zip", &bad_ln, "127.0.0.1"));

    online_rom_index_free(&aidx);

    /* 4. Arcade & TATE Online Lobby ([ARC]/[TATE] badges, 6-state system filter), Waiting Room,
     *    Host Popup, and Game Action Popup (Horizontal + TATE rot90) overscan verification */
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, true, "USB PAD");
    online_ui_load_demo_arcade_state(ui, "arcade-lobbies");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-01-lobbies-all", &canvas);

    ui->sys_filter = ONLINE_SYS_ARCADE;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-01b-lobbies-arc", &canvas);

    ui->sys_filter = ONLINE_SYS_TATE;
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == true);
    assert_safe_bounds("arc-01c-lobbies-tate", &canvas);

    /* Arcade & TATE Waiting Rooms */
    online_ui_load_demo_arcade_state(ui, "arcade-waiting");
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-02-waiting-horiz", &canvas);

    online_ui_load_demo_arcade_state(ui, "tate-waiting");
    canvas.rot90 = true;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-02b-waiting-tate", &canvas);
    canvas.rot90 = false;

    /* Arcade & TATE Host Popups */
    online_ui_set_tate_mode(ui, false);
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->popup = ONLINE_POPUP_HOST;
    ui->host_rom_idx = 0; /* CPS2 Horizontal */
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-03-host-horiz", &canvas);

    online_ui_set_tate_mode(ui, true);
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->popup = ONLINE_POPUP_HOST;
    ui->host_rom_idx = 1; /* TATE FBA2012 */
    canvas.rot90 = true;
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("arc-03b-host-tate", &canvas);
    canvas.rot90 = false;

    online_ui_free(ui);
    free(ui);

    /* Arcade Horizontal & TATE Game Action Popups (PLAY / PLAY ONLINE / BACK) */
    game_popup_t gp;
    game_popup_init(&gp, ARCADE, "Marvel vs Capcom",
                    "sd:/roms/arcade/cps2/mvsc.zip",
                    "zip  cps2", true);
    assert(!gp.has_mods && gp.has_online && gp.action_count == 3);
    assert(gp.actions[0] == GAME_ACT_PLAY && gp.actions[1] == GAME_ACT_PLAY_ONLINE && gp.actions[2] == GAME_ACT_BACK);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("arc-04-game-action-horiz", &canvas);
    game_popup_free(&gp);

    canvas.rot90 = true;
    game_popup_init(&gp, ARCADE_TATE, "DoDonPachi",
                    "sd:/roms/arcade/TATE/classic/ddonpach.zip",
                    "zip  classic", true);
    assert(!gp.has_mods && gp.has_online && gp.action_count == 3);
    assert(gp.actions[0] == GAME_ACT_PLAY && gp.actions[1] == GAME_ACT_PLAY_ONLINE && gp.actions[2] == GAME_ACT_BACK);
    game_popup_draw(&gp, &canvas, false);
    assert_safe_bounds("arc-05-game-action-tate", &canvas);
    game_popup_free(&gp);

    puts("[PASS] Arcade & TATE Stage 1 ZIP indexing, all 9 wired-in DOL handoffs, [ARC]/[TATE] UI & safe borders");
}

static void assert_tate_safe_bounds(const char *label, const online_canvas_t *c)
{
    /* In rot90 portrait mode (240x320 -> 90 deg CCW into 320x240 XFB):
     *   px_x = logical_y  => logical_y in [16..304] iff px_x in [16..304]
     *   px_y = 239 - lx   => logical_x in [16..224] iff px_y in [16..224] */
    int log_y0 = c->min_x;
    int log_y1 = c->max_x;
    int log_x0 = ONLINE_TATE_W - c->max_y;
    int log_x1 = ONLINE_TATE_W - c->min_y;
    if (!c->rot90 ||
        log_x0 < ONLINE_TATE_SAFE_X0 || log_x1 > ONLINE_TATE_SAFE_X1 ||
        log_y0 < ONLINE_TATE_SAFE_Y0 || log_y1 > ONLINE_TATE_SAFE_Y1) {
        fprintf(stderr, "TATE OVERSCAN FAIL [%s]: logical x=%d..%d (limit 16..224), y=%d..%d (limit 16..304)\n",
                label, log_x0, log_x1, log_y0, log_y1);
        abort();
    }
    printf("  [TATE SAFE] %-22s log_x=%d..%d, log_y=%d..%d (xfb %d..%d x %d..%d)\n",
           label, log_x0, log_x1, log_y0, log_y1, c->min_x, c->max_x, c->min_y, c->max_y);
}

static void test_tate_online_and_dynamic_pills(void)
{
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, false, "USB PAD");

    /* 1. Unified Online Lobby: Dynamic Live-Only Tabs [ALL] [SNES] [ARC] [TATE] + Auto-Rotation on TATE Tab */
    online_ui_load_demo_horiz_dynamic_state(ui);
    assert(!online_ui_is_rot90(ui));
    assert(ui->sys_filter == ONLINE_SYS_ALL);

    int pills[ONLINE_SYS_COUNT];
    int npills = online_ui_build_dynamic_pills(ui, pills);
    /* Unified demo has SNES (1), ARC (2), TATE (4), 0 NES, 0 GEN -> [ALL, SNES, ARC, TATE]! */
    assert(npills == 4);
    assert(pills[0] == ONLINE_SYS_ALL);
    assert(pills[1] == ONLINE_SYS_SNES);
    assert(pills[2] == ONLINE_SYS_ARCADE);
    assert(pills[3] == ONLINE_SYS_TATE);
    assert(!strcmp(online_ui_sys_pill_label(pills[0]), "ALL"));
    assert(!strcmp(online_ui_sys_pill_label(pills[1]), "SNES"));
    assert(!strcmp(online_ui_sys_pill_label(pills[2]), "ARC"));
    assert(!strcmp(online_ui_sys_pill_label(pills[3]), "TATE"));

    /* On ALL tab: horizontal 320x240, shows ONLY the 3 horizontal rooms (NO TATE rooms mixed into ALL!) */
    int vis[ONLINE_MAX_ROOMS];
    int nvis = online_ui_visible_rooms(ui, vis);
    assert(nvis == 3);
    for (int i = 0; i < nvis; i++) {
        assert(strcasecmp(ui->rooms[vis[i]].system, "tate") != 0);
        assert(strcasecmp(ui->rooms[vis[i]].orientation, "tate") != 0);
    }
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("unified-01-horiz-all", &canvas);

    /* Cycle unified tabs via OK_TWO: ALL -> SNES (horiz) -> ARC (horiz) -> TATE (rot90!) -> ALL (horiz!) */
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_SNES);
    assert(!online_ui_is_rot90(ui));
    assert(online_ui_visible_rooms(ui, vis) == 1);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("unified-02-horiz-snes", &canvas);

    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_ARCADE);
    assert(!online_ui_is_rot90(ui));
    assert(online_ui_visible_rooms(ui, vis) == 2);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("unified-03-horiz-arc", &canvas);

    /* Switching onto TATE tab immediately rotates the lobby 90 deg (240x320) & lists TATE rooms ONLY! */
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_TATE);
    assert(online_ui_is_rot90(ui));
    assert(ui->tate_ui == true);
    nvis = online_ui_visible_rooms(ui, vis);
    assert(nvis == 4);
    for (int i = 0; i < nvis; i++) {
        assert(strcasecmp(ui->rooms[vis[i]].system, "tate") == 0);
    }
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == true);
    assert_tate_safe_bounds("unified-04-rot90-tate", &canvas);

    /* Switching off TATE tab via OK_TWO wraps to ALL and immediately returns to horizontal 320x240! */
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_ALL);
    assert(!online_ui_is_rot90(ui));
    assert(ui->tate_ui == false);
    assert(online_ui_visible_rooms(ui, vis) == 3);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("unified-05-back-to-all", &canvas);

    /* Switching via OK_ZL from ALL jumps back to TATE (rot90=true), then OK_LEFT goes to ARC (rot90=false)! */
    online_ui_handle_input(ui, OK_ZL, false);
    assert(ui->sys_filter == ONLINE_SYS_TATE && online_ui_is_rot90(ui));
    online_ui_handle_input(ui, OK_LEFT, false);
    assert(ui->sys_filter == ONLINE_SYS_ARCADE && !online_ui_is_rot90(ui));

    /* Switching onto TATE via OK_TWO, then OK_RIGHT goes to ALL (rot90=false)! */
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_TATE && online_ui_is_rot90(ui));
    online_ui_handle_input(ui, OK_RIGHT, false);
    assert(ui->sys_filter == ONLINE_SYS_ALL && !online_ui_is_rot90(ui));

    /* 2. Dynamic Fallback: If last TATE room closes while on TATE tab -> falls back to ALL & horizontal! */
    ui->sys_filter = ONLINE_SYS_TATE;
    ui->tate_ui = true;
    ui->room_count = 3; /* Keep only SNES + ARC rooms; 0 TATE rooms */
    assert(online_ui_reconcile_filters(ui) == true);
    assert(ui->sys_filter == ONLINE_SYS_ALL);
    assert(!online_ui_is_rot90(ui));
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 3 && pills[0] == ONLINE_SYS_ALL &&
           pills[1] == ONLINE_SYS_SNES && pills[2] == ONLINE_SYS_ARCADE);

    /* If last SNES room also closes while on SNES -> falls back to ALL and hides SNES tab! */
    ui->sys_filter = ONLINE_SYS_SNES;
    ui->rooms[0] = ui->rooms[1];
    assert(online_ui_reconcile_filters(ui) == true);
    assert(ui->sys_filter == ONLINE_SYS_ALL);
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 2 && pills[0] == ONLINE_SYS_ALL && pills[1] == ONLINE_SYS_ARCADE);

    /* Zero live rooms: ONLY [ALL] tab shown, horizontal 320x240, Host popup still works cleanly! */
    ui->room_count = 0;
    assert(online_ui_reconcile_filters(ui) == false);
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 1 && pills[0] == ONLINE_SYS_ALL);
    assert(online_ui_visible_rooms(ui, vis) == 0);
    online_ui_handle_input(ui, OK_TWO, false);
    assert(ui->sys_filter == ONLINE_SYS_ALL && !online_ui_is_rot90(ui));
    online_ui_handle_input(ui, OK_PLUS, false);
    assert(ui->popup == ONLINE_POPUP_HOST);
    online_ui_handle_input(ui, OK_B, false);
    assert(ui->popup == ONLINE_POPUP_NONE);

    /* 3. Entering Online from Scanline's TATE menu pre-selects [TATE] tab & rotates immediately! */
    online_ui_load_demo_horiz_dynamic_state(ui);
    online_ui_set_tate_mode(ui, true);
    assert(ui->sys_filter == ONLINE_SYS_TATE);
    assert(online_ui_is_rot90(ui));
    assert(online_ui_visible_rooms(ui, vis) == 4);

    /* Even with 0 live rooms on entry from TATE menu, stays rotated with [TATE] until switched to [ALL] */
    ui->room_count = 0;
    assert(online_ui_reconcile_filters(ui) == false);
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 2 && pills[0] == ONLINE_SYS_ALL && pills[1] == ONLINE_SYS_TATE);
    assert(online_ui_is_rot90(ui));
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-01c-lobbies-empty", &canvas);
    online_ui_handle_input(ui, OK_RIGHT, false);
    assert(ui->sys_filter == ONLINE_SYS_ALL && !online_ui_is_rot90(ui));
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 1 && pills[0] == ONLINE_SYS_ALL);

    /* 4. Stress-test ALL 6 system tabs live simultaneously ([ALL][NES][SNES][GEN][ARC][TATE]) in both orientations */
    online_ui_load_demo_horiz_dynamic_state(ui);
    /* Add NES + GEN rooms */
    ui->rooms[ui->room_count] = ui->rooms[0];
    strcpy(ui->rooms[ui->room_count].system, "nes");
    strcpy(ui->rooms[ui->room_count].engine, "fceugx");
    ui->room_count++;
    ui->rooms[ui->room_count] = ui->rooms[0];
    strcpy(ui->rooms[ui->room_count].system, "genesis");
    strcpy(ui->rooms[ui->room_count].engine, "genplus-gx");
    ui->room_count++;
    npills = online_ui_build_dynamic_pills(ui, pills);
    assert(npills == 6);
    assert(pills[0] == ONLINE_SYS_ALL && pills[1] == ONLINE_SYS_NES &&
           pills[2] == ONLINE_SYS_SNES && pills[3] == ONLINE_SYS_GENESIS &&
           pills[4] == ONLINE_SYS_ARCADE && pills[5] == ONLINE_SYS_TATE);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("unified-all6-horiz", &canvas);
    ui->sys_filter = ONLINE_SYS_TATE;
    ui->tate_ui = true;
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == true);
    assert_tate_safe_bounds("unified-all6-tate", &canvas);

    /* 5. TATE Host popup ROM cycling stays strictly inside TATE ROMs (never selects horizontal ROMs!) */
    online_ui_load_demo_tate_state(ui, "tate-host");
    assert(online_ui_is_rot90(ui));
    assert(ui->roms.items[ui->host_rom_idx].core == ARCADE_TATE);
    for (int step = 0; step < 5; step++) {
        online_ui_handle_input(ui, OK_RIGHT, false);
        assert(ui->roms.items[ui->host_rom_idx].core == ARCADE_TATE);
    }

    /* 6. Strict 240x320 Portrait Safe-Border Audit (x:16..224, y:16..304) across ALL TATE Online screens & popups */
    online_ui_load_demo_tate_state(ui, "tate-lobbies");
    assert(ui->sys_filter == ONLINE_SYS_TATE && online_ui_is_rot90(ui));
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-01-lobbies", &canvas);

    ui->tab = ONLINE_TAB_FRIENDS;
    ui->social.friend_count = 1;
    strcpy(ui->social.friends[0].handle, "SHMUP97#3041");
    strcpy(ui->social.friends[0].status, "in_lobby");
    strcpy(ui->social.friends[0].room_code, "T9D4");
    strcpy(ui->social.friends[0].title, "DODONPACHI");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-01d-friends", &canvas);

    ui->show_blocks = true;
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-01e-blocks", &canvas);
    ui->show_blocks = false;

    online_ui_load_demo_tate_state(ui, "tate-waiting");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-02-waiting", &canvas);

    ui->active_room.player_count = 1;
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-02b-waiting-p1", &canvas);

    online_ui_load_demo_tate_state(ui, "tate-code");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-03-code-popup", &canvas);

    online_ui_load_demo_tate_state(ui, "tate-host");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-04-host-popup", &canvas);

    online_ui_load_demo_tate_state(ui, "tate-lobbies");
    ui->popup = ONLINE_POPUP_ADD_FRIEND;
    strcpy(ui->friend_buf, "SHMUP97#3041");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-05-add-friend", &canvas);

    online_ui_load_demo_tate_state(ui, "tate-tag");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-06-tag-setup", &canvas);

    online_ui_load_demo_tate_state(ui, "tate-pause");
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("tate-07-pause", &canvas);

    online_ui_free(ui);
    free(ui);
    puts("[PASS] Unified Online Lobby TATE tab rotation, dynamic live-only pills & strict 16px CRT safe bounds");
}

static void test_offline_large_bps_and_offline_diag(void)
{
    /* Verify >256 KB (610 KB, like Joel's 609 KB Star Ocean: Blue Sphere BPS) works offline
     * while online ephemeral relay remains strictly capped at 256 KB. */
    const size_t rom_sz = 640u * 1024u;
    uint8_t *base_rom = malloc(rom_sz);
    uint8_t *target_rom = malloc(rom_sz);
    assert(base_rom && target_rom);
    for (size_t i = 0; i < rom_sz; i++) {
        base_rom[i] = (uint8_t)((i * 31u + 17u) & 0xffu);
        target_rom[i] = (uint8_t)(base_rom[i] ^ 0xa5u);
    }

    /* Build a valid ~640 KB TargetRead BPS patch (> 256 KB online cap, <= 4 MB offline cap) */
    uint8_t *big_bps = malloc(rom_sz + 128u);
    assert(big_bps != NULL);
    size_t pos = 0;
    memcpy(big_bps, "BPS1", 4); pos += 4;
    pos += encode_bps_varint(rom_sz, big_bps + pos);
    pos += encode_bps_varint(rom_sz, big_bps + pos);
    pos += encode_bps_varint(0, big_bps + pos);
    /* Action 1 (TargetRead) for all rom_sz bytes */
    pos += encode_bps_varint(((uint64_t)(rom_sz - 1u) << 2) | 1u, big_bps + pos);
    memcpy(big_bps + pos, target_rom, rom_sz);
    pos += rom_sz;
    uint32_t src_crc = online_patch_crc32(base_rom, rom_sz);
    uint32_t dst_crc = online_patch_crc32(target_rom, rom_sz);
    for (int i = 0; i < 4; i++) big_bps[pos++] = (uint8_t)((src_crc >> (i * 8)) & 0xffu);
    for (int i = 0; i < 4; i++) big_bps[pos++] = (uint8_t)((dst_crc >> (i * 8)) & 0xffu);
    uint32_t pat_crc = online_patch_crc32(big_bps, pos);
    for (int i = 0; i < 4; i++) big_bps[pos++] = (uint8_t)((pat_crc >> (i * 8)) & 0xffu);
    assert(pos > 609660u && pos <= OFFLINE_PATCH_MAX_SIZE);

    /* Online 256 KB cap MUST still reject it */
    assert(!online_patch_validate(big_bps, pos, NULL));
    uint8_t *tmp_out = NULL;
    size_t tmp_len = 0;
    assert(!online_patch_apply(base_rom, rom_sz, big_bps, pos, &tmp_out, &tmp_len, NULL, NULL, NULL));

    /* Offline 4 MB cap MUST accept and apply it cleanly */
    online_patch_info_t pinfo;
    assert(online_patch_validate_offline(big_bps, pos, &pinfo));
    assert(pinfo.format == ONLINE_PATCH_FMT_BPS && pinfo.size == pos);
    assert(online_patch_apply_offline(base_rom, rom_sz, big_bps, pos, &tmp_out, &tmp_len, NULL, NULL, NULL));
    assert(tmp_len == rom_sz && memcmp(tmp_out, target_rom, rom_sz) == 0);
    free(tmp_out);

    /* Write GBC ROM + 640 KB Star Ocean BPS patch and verify MODS picker + offline launch */
    mkdir("sd:/vbagx", 0777);
    mkdir("sd:/vbagx/roms", 0777);
    mkdir("sd:/vbagx/roms/GBC", 0777);
    online_patch_ensure_system_dir(GBC);
    const char *gbc_rom_path = "sd:/vbagx/roms/GBC/Star Ocean - Blue Sphere (Japan).gbc";
    const char *gbc_bps_path = "sd:/patches/gbc/Star Ocean - Blue Sphere [English - VIRA].bps";
    FILE *rf = fopen(gbc_rom_path, "wb");
    assert(rf && fwrite(base_rom, 1, rom_sz, rf) == rom_sz && fclose(rf) == 0);
    FILE *pf = fopen(gbc_bps_path, "wb");
    assert(pf && fwrite(big_bps, 1, pos, pf) == pos && fclose(pf) == 0);

    /* Also drop >256 KB BPS into sd:/patches/nes/ to confirm online NES scan still rejects >256 KB */
    const char *nes_big_path = "sd:/patches/nes/OVER_256KB_OFFLINE_ONLY.bps";
    FILE *npf = fopen(nes_big_path, "wb");
    assert(npf && fwrite(big_bps, 1, pos, npf) == pos && fclose(npf) == 0);

    online_patch_index_t nes_online_idx;
    online_patch_index_init(&nes_online_idx);
    online_patch_index_scan_nes(&nes_online_idx);
    assert(online_patch_index_find_sha(&nes_online_idx, pinfo.sha256) == NULL);
    online_patch_index_free(&nes_online_idx);
    remove(nes_big_path);

    /* Offline GBC MODS picker MUST discover, match, and launch the >609 KB BPS patch
     * AND Option 1 A-button gating must open popup for modded/online games while
     * launching unmodded offline games directly. */
    const char *gbc_licensed_dir = "sd:/vbagx/roms/GBC/Licensed";
    mkdir(gbc_licensed_dir, 0777);
    const char *so_jp_path = "sd:/vbagx/roms/GBC/Licensed/Star Ocean - Blue Sphere (Japan) (SGB Enhanced) (GB Compatible).gbc";
    FILE *sof = fopen(so_jp_path, "wb");
    assert(sof && fwrite(base_rom, 1, rom_sz, sof) == rom_sz && fclose(sof) == 0);
    const char *tetris_path = "sd:/vbagx/roms/GBC/Licensed/Tetris (World).gbc";
    FILE *tf = fopen(tetris_path, "wb");
    assert(tf && fwrite(base_rom, 1, 1024, tf) == 1024 && fclose(tf) == 0);

    /* Verify all 20 cartridge systems have patch slugs and exactly 5 systems have Online */
    int slug_cnt = 0, online_cnt = 0;
    for (int c = 0; c < CORES; c++) {
        if (online_patch_system_slug((enum core)c)) slug_cnt++;
        if (game_popup_core_has_online((enum core)c)) online_cnt++;
    }
    assert(slug_cnt == 20);
    assert(online_cnt == 5);
    assert(game_popup_core_has_online(NES) && game_popup_core_has_online(SNES) &&
           game_popup_core_has_online(GENESIS) && game_popup_core_has_online(ARCADE) &&
           game_popup_core_has_online(ARCADE_TATE));
    assert(!game_popup_core_has_online(GBC) && !game_popup_core_has_online(GBA) &&
           !game_popup_core_has_online(PSX));

    /* Option 1 gating checks */
    assert(online_patch_find_for_rom(GBC, "Star Ocean - Blue Sphere", so_jp_path, NULL, NULL, 0) == 1);
    assert(game_popup_should_open_on_a_for_rom(GBC, "Star Ocean - Blue Sphere", so_jp_path, true) == true);
    assert(online_patch_find_for_rom(GBC, "Tetris", tetris_path, NULL, NULL, 0) == 0);
    assert(game_popup_should_open_on_a_for_rom(GBC, "Tetris", tetris_path, true) == false);
    assert(game_popup_should_open_on_a_for_rom(PSX, "Ridge Racer", "sd:/wiisxrx/isos/Ridge Racer.cue", true) == false);
    /* Online-supported systems ALWAYS open popup on A even with 0 patches */
    assert(game_popup_should_open_on_a_for_rom(NES, "Unmodded NES Game", "sd:/fceugx/roms/NES/Unmodded.nes", true) == true);
    assert(game_popup_should_open_on_a_for_rom(SNES, "Unmodded SNES Game", "sd:/snes9xgx/roms/Unmodded.sfc", true) == true);
    assert(game_popup_should_open_on_a_for_rom(GENESIS, "Unmodded Gen Game", "sd:/genplus/roms/Unmodded.md", true) == true);
    assert(game_popup_should_open_on_a_for_rom(ARCADE, "Marvel vs Capcom", "sd:/roms/arcade/cps2/mvsc.zip", true) == true);
    assert(game_popup_should_open_on_a_for_rom(ARCADE_TATE, "DoDonPachi", "sd:/roms/arcade/TATE/classic/ddonpach.zip", true) == true);

    /* Non-online GBA with a matching patch opens popup on A too */
    online_patch_ensure_system_dir(GBA);
    static const uint8_t tiny_ips[] = { 'P','A','T','C','H', 0,0,4, 0,2, 0xAA,0xBB, 'E','O','F' };
    FILE *gbap = fopen("sd:/patches/gba/Mother 3 [English].ips", "wb");
    assert(gbap && fwrite(tiny_ips, 1, sizeof tiny_ips, gbap) == sizeof tiny_ips && fclose(gbap) == 0);
    assert(game_popup_should_open_on_a_for_rom(GBA, "Mother 3", "sd:/vbagx/roms/GBA/Mother 3 (Japan).gba", true) == true);
    assert(game_popup_should_open_on_a_for_rom(GBA, "Metroid Fusion", "sd:/vbagx/roms/GBA/Metroid Fusion (USA).gba", true) == false);
    remove("sd:/patches/gba/Mother 3 [English].ips");

    game_popup_t *gp = calloc(1, sizeof *gp);
    assert(gp != NULL);
    game_popup_init(gp, GBC, "Star Ocean - Blue Sphere", so_jp_path, "GBC", true);
    assert(gp->has_mods && !gp->has_online);
    assert(game_popup_should_open_on_a(gp) == true);
    assert(gp->patches.count >= 1 && gp->matched_count == 1);
    assert(gp->action_count == 3 && gp->actions[0] == GAME_ACT_PLAY &&
           gp->actions[1] == GAME_ACT_MODS && gp->actions[2] == GAME_ACT_BACK);
    assert(gp->action_sel == 0);
    assert(strcmp(gp->patches.items[gp->matched_idx[0]].path, gbc_bps_path) == 0);

    /* Verify A->A launches cleanly when PLAY is default-selected */
    game_popup_handle_input(gp, OK_A);
    assert(gp->result == GAME_POPUP_RES_PLAY_CLEAN);
    gp->result = GAME_POPUP_RES_OPEN;

    /* Verify Horizontal + TATE safe bounds for GBC Star Ocean Game Action Popup & Mods Picker */
    static uint32_t gfb[ONLINE_W * ONLINE_H];
    online_canvas_t gcanvas;
    online_canvas_init(&gcanvas, gfb, true);
    game_popup_draw(gp, &gcanvas, false);
    assert_safe_bounds("option1-gbc-star-ocean-horiz", &gcanvas);
    gcanvas.rot90 = true;
    game_popup_draw(gp, &gcanvas, false);
    assert_tate_safe_bounds("option1-gbc-star-ocean-tate", &gcanvas);

    /* Navigate DOWN -> A (MODS (1)) -> A (English - VIRA) -> GAME_POPUP_RES_PLAY_MOD */
    game_popup_handle_input(gp, OK_DOWN);
    game_popup_handle_input(gp, OK_A);
    assert(gp->view == GAME_POPUP_VIEW_MODS);
    gcanvas.rot90 = false;
    game_popup_draw(gp, &gcanvas, false);
    assert_safe_bounds("option1-gbc-mods-horiz", &gcanvas);
    gcanvas.rot90 = true;
    game_popup_draw(gp, &gcanvas, false);
    assert_tate_safe_bounds("option1-gbc-mods-tate", &gcanvas);
    game_popup_handle_input(gp, OK_A);
    assert(gp->result == GAME_POPUP_RES_PLAY_MOD);
    assert(strcmp(gp->chosen_patch_path, gbc_bps_path) == 0);
    assert(strcmp(gp->chosen_mod_label, "English - VIRA") == 0);

    command_t cmd;
    char cached[ROM_PATH], err[64];
    assert(online_patch_prepare_offline_launch(GBC, so_jp_path, gp->chosen_patch_path,
                                               "Star Ocean - Blue Sphere", gp->chosen_mod_label,
                                               &cmd, cached, NULL, NULL, NULL, err));
    assert(cached[0] != 0 && strstr(cached, "sd:/menu240/modcache/gbc/") != NULL);
    assert(strstr(cmd.bytes, "sd:/apps/vbagx/boot.dol") != NULL);
    /* Verify stock JP ROM was NOT mutated */
    uint8_t *check_orig = malloc(rom_sz);
    assert(check_orig != NULL);
    FILE *chkf = fopen(so_jp_path, "rb");
    assert(chkf && fread(check_orig, 1, rom_sz, chkf) == rom_sz && fclose(chkf) == 0);
    assert(memcmp(check_orig, base_rom, rom_sz) == 0);
    free(check_orig);
    assert(online_patch_count_all_systems() >= 1);
    game_popup_free(gp);
    free(gp);

    /* Verify OFFLINE MODE screen with diagnostic error stays strictly within 16px CRT safe bounds */
    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, true, "USB PAD");
    ui->authenticated = false;
    strcpy(ui->client.host, "198.51.100.10");
    ui->client.port = 8080;
    strcpy(ui->client.last_error_msg, "CONNECTION TIMED OUT");
    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("offline-diag-horiz", &canvas);

    online_ui_set_tate_mode(ui, true);
    canvas.rot90 = true;
    online_ui_draw(ui, &canvas);
    assert_tate_safe_bounds("offline-diag-tate", &canvas);

    online_ui_free(ui);
    free(ui);
    free(big_bps);
    free(target_rom);
    free(base_rom);
    puts("[PASS] Offline 4 MB patch cap (640 KB GBC BPS), 256 KB online cap preserved & OFFLINE diagnostics safe bounds");
}

static void test_locked_host_and_over_512_roms(void)
{
    /* Reproduce Joel's real Wii SD card: >700 NES ROMs + SNES Metal Warriors +
     * Genesis Streets of Rage 2 + Arcade Horizontal + Arcade TATE. */
    mkdir("sd:/fceugx", 0777);
    mkdir("sd:/fceugx/roms", 0777);
    mkdir("sd:/fceugx/roms/NES", 0777);
    mkdir("sd:/snes9xgx", 0777);
    mkdir("sd:/snes9xgx/roms", 0777);
    mkdir("sd:/genplus", 0777);
    mkdir("sd:/genplus/roms", 0777);
    mkdir("sd:/roms", 0777);
    mkdir("sd:/roms/arcade", 0777);
    mkdir("sd:/roms/arcade/cps2", 0777);
    mkdir("sd:/roms/arcade/TATE", 0777);
    mkdir("sd:/roms/arcade/TATE/classic", 0777);

    /* Write 750 NES ROMs starting with "10-Yard Fight (USA).nes" (exceeds old 512 cap!) */
    uint8_t nes_buf[32];
    memcpy(nes_buf, "NES\x1a\x01\x01\x00\x00", 8);
    {
        FILE *f = fopen("sd:/fceugx/roms/NES/10-Yard Fight (USA).nes", "wb");
        assert(f != NULL);
        memset(nes_buf + 8, 0x10, 24);
        assert(fwrite(nes_buf, 1, sizeof nes_buf, f) == sizeof nes_buf && fclose(f) == 0);
    }
    for (int i = 0; i < 749; i++) {
        char p[256];
        snprintf(p, sizeof p, "sd:/fceugx/roms/NES/NES Bulk %03d (USA).nes", i);
        nes_buf[8] = (uint8_t)(i & 0xff);
        nes_buf[9] = (uint8_t)((i >> 8) & 0xff);
        FILE *f = fopen(p, "wb");
        assert(f && fwrite(nes_buf, 1, sizeof nes_buf, f) == sizeof nes_buf && fclose(f) == 0);
    }

    /* SNES Metal Warriors (USA).sfc */
    uint8_t mw_rom[8192];
    for (size_t i = 0; i < sizeof mw_rom; i++) mw_rom[i] = (uint8_t)((i * 53u + 19u) & 0xffu);
    const char *mw_path = "sd:/snes9xgx/roms/Metal Warriors (USA).sfc";
    {
        FILE *f = fopen(mw_path, "wb");
        assert(f && fwrite(mw_rom, 1, sizeof mw_rom, f) == sizeof mw_rom && fclose(f) == 0);
    }
    char mw_sha[65];
    assert(online_rom_hash_file_for_core(SNES, mw_path, mw_sha, NULL));

    /* Genesis Streets of Rage 2 (USA).md */
    uint8_t sor2_rom[16384];
    for (size_t i = 0; i < sizeof sor2_rom; i++) sor2_rom[i] = (uint8_t)((i * 37u + 11u) & 0xffu);
    memcpy(sor2_rom + 0x100, "SEGA GENESIS    ", 16);
    const char *sor2_path = "sd:/genplus/roms/Streets of Rage 2 (USA).md";
    {
        FILE *f = fopen(sor2_path, "wb");
        assert(f && fwrite(sor2_rom, 1, sizeof sor2_rom, f) == sizeof sor2_rom && fclose(f) == 0);
    }
    char sor2_sha[65];
    assert(online_rom_hash_file_for_core(GENESIS, sor2_path, sor2_sha, NULL));

    /* Arcade Horizontal & TATE */
    const char *mvsc_path = "sd:/roms/arcade/cps2/mvsc.zip";
    const char *ddp_path  = "sd:/roms/arcade/TATE/classic/ddonpach.zip";
    char mvsc_sha[65], ddp_sha[65];
    assert(online_rom_hash_file_for_core(ARCADE, mvsc_path, mvsc_sha, NULL));
    assert(online_rom_hash_file_for_core(ARCADE_TATE, ddp_path, ddp_sha, NULL));

    /* 1. Scan all Online systems -> MUST index >750 ROMs across ALL 5 systems with lazy SHA-256! */
    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, true, "USB PAD");
    assert(ui->roms.count >= 754);

    int cnt_nes = 0, cnt_snes = 0, cnt_gen = 0, cnt_arc = 0, cnt_tate = 0, cnt_unhashed = 0;
    for (int i = 0; i < ui->roms.count; i++) {
        if (ui->roms.items[i].core == NES) cnt_nes++;
        else if (ui->roms.items[i].core == SNES) cnt_snes++;
        else if (ui->roms.items[i].core == GENESIS) cnt_gen++;
        else if (ui->roms.items[i].core == ARCADE) cnt_arc++;
        else if (ui->roms.items[i].core == ARCADE_TATE) cnt_tate++;
        if (ui->roms.items[i].sha256[0] == '\0') cnt_unhashed++;
    }
    assert(cnt_nes >= 750);
    assert(cnt_snes >= 1 && cnt_gen >= 1 && cnt_arc >= 1 && cnt_tate >= 1);
    assert(cnt_unhashed == ui->roms.count); /* Strictly lazy: zero eager hashing on scan! */

    /* Lazy SHA-256 matching still finds SNES Metal Warriors & Genesis & Arcade & TATE beyond 512! */
    const online_rom_entry_t *found_mw = online_rom_index_match_room(&ui->roms, SNES, "METAL WARRIORS", mw_sha, true);
    assert(found_mw != NULL && found_mw->core == SNES && strcmp(found_mw->path, mw_path) == 0);
    const online_rom_entry_t *found_sor2 = online_rom_index_find_sha_for_core(&ui->roms, GENESIS, sor2_sha);
    assert(found_sor2 != NULL && found_sor2->core == GENESIS && strcmp(found_sor2->path, sor2_path) == 0);
    const online_rom_entry_t *found_mvsc = online_rom_index_find_sha_for_core(&ui->roms, ARCADE, mvsc_sha);
    assert(found_mvsc != NULL && found_mvsc->core == ARCADE && strcmp(found_mvsc->path, mvsc_path) == 0);
    const online_rom_entry_t *found_ddp = online_rom_index_find_sha_for_core(&ui->roms, ARCADE_TATE, ddp_sha);
    assert(found_ddp != NULL && found_ddp->core == ARCADE_TATE && strcmp(found_ddp->path, ddp_path) == 0);

    static uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    /* 2. PLAY ONLINE on SNES Metal Warriors -> HOST SNES MATCH [SNES9XGX] LOCKED to METAL WARRIORS,
     *    NO ROM-picker row, NEVER NES 10-Yard Fight! */
    online_ui_open_host_for_game(ui, SNES, "Metal Warriors", mw_path, NULL);
    assert(ui->popup == ONLINE_POPUP_HOST);
    assert(ui->host_rom_locked == true);
    assert(!online_ui_is_rot90(ui));
    assert(ui->host_row == 5); /* Starts cleanly on CREATE ROOM & OPEN LOBBY */

    const online_rom_entry_t *act = online_ui_host_active_rom(ui);
    assert(act != NULL);
    assert(act->core == SNES);
    assert(strcmp(act->engine, "snes9xgx") == 0);
    assert(strcmp(act->title, "Metal Warriors") == 0);
    assert(strcmp(act->path, mw_path) == 0);
    assert(strcmp(act->sha256, mw_sha) == 0);

    int rows[6];
    int nrows = online_ui_host_visible_rows(ui, rows);
    assert(nrows >= 4 && nrows <= 5);
    bool has_rom_row = false, has_vis = false, has_mode = false, has_delay = false, has_create = false;
    for (int i = 0; i < nrows; i++) {
        if (rows[i] == 0) has_rom_row = true;
        if (rows[i] == 2) has_vis = true;
        if (rows[i] == 3) has_mode = true;
        if (rows[i] == 4) has_delay = true;
        if (rows[i] == 5) has_create = true;
    }
    assert(!has_rom_row && has_vis && has_mode && has_delay && has_create);

    /* Navigation cycles ONLY room setup options + Create Room; NEVER lands on row 0 or changes ROM! */
    for (int step = 0; step < 12; step++) {
        online_ui_handle_input(ui, OK_DOWN, false);
        assert(ui->host_row != 0);
        online_ui_handle_input(ui, OK_RIGHT, false);
        const online_rom_entry_t *cur = online_ui_host_active_rom(ui);
        assert(cur != NULL && cur->core == SNES && strcmp(cur->path, mw_path) == 0);
    }
    /* Strict 16px CRT safe area + comfortable bezel margin check */
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("host-locked-snes-mw", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    assert(canvas.min_x >= 28 && canvas.max_x <= 294 && canvas.min_y >= 22 && canvas.max_y <= 216);

    /* 3. PLAY ONLINE on Genesis Streets of Rage 2 -> HOST GENESIS MATCH [GENPLUS-GX] locked */
    online_ui_open_host_for_game(ui, GENESIS, "Streets of Rage 2", sor2_path, NULL);
    assert(ui->host_rom_locked == true && !online_ui_is_rot90(ui) && ui->host_row == 5);
    act = online_ui_host_active_rom(ui);
    assert(act && act->core == GENESIS && strcmp(act->engine, "genplus-gx") == 0 &&
           strcmp(act->title, "Streets of Rage 2") == 0 && strcmp(act->sha256, sor2_sha) == 0);
    nrows = online_ui_host_visible_rows(ui, rows);
    for (int i = 0; i < nrows; i++) assert(rows[i] != 0);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("host-locked-genesis", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    assert(canvas.min_x >= 28 && canvas.max_x <= 294 && canvas.min_y >= 22 && canvas.max_y <= 216);

    /* 4. PLAY ONLINE on Arcade Horizontal Marvel vs Capcom -> HOST ARCADE MATCH [CPS2] locked, 4 rows (no ROM/PATCH) */
    online_ui_open_host_for_game(ui, ARCADE, "Marvel vs Capcom", mvsc_path, NULL);
    assert(ui->host_rom_locked == true && !online_ui_is_rot90(ui) && ui->host_row == 5);
    act = online_ui_host_active_rom(ui);
    assert(act && act->core == ARCADE && strcmp(act->engine, "fbalpha2012_cps2") == 0 &&
           strcmp(act->title, "Marvel vs Capcom") == 0 && strcmp(act->sha256, mvsc_sha) == 0);
    nrows = online_ui_host_visible_rows(ui, rows);
    assert(nrows == 4 && rows[0] == 2 && rows[1] == 3 && rows[2] == 4 && rows[3] == 5);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("host-locked-arcade", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    assert(canvas.min_x >= 28 && canvas.max_x <= 294 && canvas.min_y >= 22 && canvas.max_y <= 216);

    /* 5. PLAY ONLINE on Arcade TATE DoDonPachi -> rotated 90-degree HOST TATE ROOM [FBA2012] locked */
    online_ui_open_host_for_game(ui, ARCADE_TATE, "DoDonPachi", ddp_path, NULL);
    assert(ui->host_rom_locked == true && online_ui_is_rot90(ui) && ui->host_row == 5);
    act = online_ui_host_active_rom(ui);
    assert(act && act->core == ARCADE_TATE && strcmp(act->engine, "fbalpha2012") == 0 &&
           strcmp(act->title, "DoDonPachi") == 0 && strcmp(act->sha256, ddp_sha) == 0);
    nrows = online_ui_host_visible_rows(ui, rows);
    assert(nrows == 4 && rows[0] == 2 && rows[1] == 3 && rows[2] == 4 && rows[3] == 5);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == true);
    assert_tate_safe_bounds("host-locked-tate", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    {
        int log_x0 = ONLINE_TATE_W - canvas.max_y;
        int log_x1 = ONLINE_TATE_W - canvas.min_y;
        int log_y0 = canvas.min_x;
        int log_y1 = canvas.max_x;
        assert(log_x0 >= 22 && log_x1 <= 218 && log_y0 >= 30 && log_y1 <= 286);
    }

    /* 6. Press B -> returns to Lobby Browser, clears lock; + HOST shows ROM picker cleanly
     *    defaulting to active lobby tab's system (SNES beyond 512 NES ROMs)! */
    online_ui_handle_input(ui, OK_B, false);
    assert(ui->popup == ONLINE_POPUP_NONE && ui->host_rom_locked == false);

    ui->room_count = 1;
    memset(&ui->rooms[0], 0, sizeof ui->rooms[0]);
    strcpy(ui->rooms[0].id, "s01");
    strcpy(ui->rooms[0].system, "snes");
    strcpy(ui->rooms[0].engine, "snes9xgx");
    strcpy(ui->rooms[0].orientation, "horizontal");
    strcpy(ui->rooms[0].title, "METAL WARRIORS");
    ui->sys_filter = ONLINE_SYS_SNES;
    ui->tate_ui = false;
    ui->entered_from_tate = false;

    online_ui_handle_input(ui, OK_PLUS, false);
    assert(ui->popup == ONLINE_POPUP_HOST);
    assert(ui->host_rom_locked == false);
    assert(ui->host_row == 0); /* ROM picker row active */
    nrows = online_ui_host_visible_rows(ui, rows);
    assert(nrows == 6 && rows[0] == 0);
    act = online_ui_host_active_rom(ui);
    assert(act != NULL && act->core == SNES); /* Defaulted cleanly to SNES tab beyond 512 NES ROMs! */
    int before_idx = ui->host_rom_idx;
    online_ui_handle_input(ui, OK_RIGHT, false);
    assert(ui->host_rom_idx != before_idx); /* ROM picker cycles cleanly */
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == false);
    assert_safe_bounds("host-unlocked-horiz", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    assert(canvas.min_x >= 28 && canvas.max_x <= 294 && canvas.min_y >= 22 && canvas.max_y <= 216);

    /* Unlocked TATE Host popup safe margin check */
    online_ui_handle_input(ui, OK_B, false);
    online_ui_set_tate_mode(ui, true);
    online_ui_handle_input(ui, OK_PLUS, false);
    assert(ui->popup == ONLINE_POPUP_HOST && !ui->host_rom_locked && ui->host_row == 0);
    act = online_ui_host_active_rom(ui);
    assert(act != NULL && act->core == ARCADE_TATE);
    online_ui_draw(ui, &canvas);
    assert(canvas.rot90 == true);
    assert_tate_safe_bounds("host-unlocked-tate", &canvas);
    online_ui_draw_host_popup_only(ui, &canvas);
    {
        int log_x0 = ONLINE_TATE_W - canvas.max_y;
        int log_x1 = ONLINE_TATE_W - canvas.min_y;
        int log_y0 = canvas.min_x;
        int log_y1 = canvas.max_x;
        assert(log_x0 >= 22 && log_x1 <= 218 && log_y0 >= 30 && log_y1 <= 286);
    }

    /* 7. Direct resolution safety: even on an empty index, PLAY ONLINE on Metal Warriors
     *    resolves SNES Metal Warriors directly and NEVER falls back to NES! */
    online_ui_t *empty_ui = calloc(1, sizeof *empty_ui);
    assert(empty_ui != NULL);
    online_ui_init(empty_ui, false, "USB PAD");
    assert(empty_ui->roms.count == 0);
    online_ui_open_host_for_rom(empty_ui, mw_path);
    act = online_ui_host_active_rom(empty_ui);
    assert(empty_ui->host_rom_locked == true);
    assert(act != NULL && act->core == SNES && strcmp(act->engine, "snes9xgx") == 0 &&
           strcmp(act->title, "Metal Warriors") == 0 && strcmp(act->sha256, mw_sha) == 0);
    online_ui_free(empty_ui);
    free(empty_ui);

    online_ui_free(ui);
    free(ui);
    puts("[PASS] >750 NES ROMs + locked-game PLAY ONLINE (SNES Metal Warriors/Gen/Arcade/TATE) + unlocked +HOST & CRT safe bounds");
}

static void test_lounge_v1_client_irc_and_240p_ui(void)
{
    /* 1. JSON parsing of GET /v1/lounge response */
    static const char sample_json[] =
        "{\"ok\":true,\"channel\":\"lobby\","
        "\"announcement\":\"SCANLINE LOUNGE LIVE * PRESS L/R FOR CHAT\","
        "\"next_id\":12,"
        "\"messages\":["
          "{\"id\":9,\"ts\":1798852632,\"kind\":\"news\",\"nick\":\"NEWS\",\"text\":\"SCANLINE LOUNGE LIVE\",\"room_id\":\"\",\"system\":\"\",\"title\":\"\"},"
          "{\"id\":10,\"ts\":1798852640,\"kind\":\"room\",\"nick\":\"JOEL\",\"text\":\"OPENED SNES: SMW [7KQM]\",\"room_id\":\"r001\",\"system\":\"snes\",\"title\":\"SMW\"},"
          "{\"id\":11,\"ts\":1798852645,\"kind\":\"invite\",\"nick\":\"CRT_KID\",\"text\":\"come play!\",\"room_id\":\"r002\",\"system\":\"arcade\",\"title\":\"MvC\"},"
          "{\"id\":12,\"ts\":1798852650,\"kind\":\"chat\",\"nick\":\"JOEL\",\"text\":\"GGs!\",\"room_id\":\"\",\"system\":\"\",\"title\":\"\"}"
        "],"
        "\"online\":["
          "{\"nick\":\"JOEL\",\"status\":\"hosting\",\"game\":\"SMW\",\"room_id\":\"r001\",\"region\":\"US-E\"},"
          "{\"nick\":\"CRT_KID\",\"status\":\"lobby\",\"game\":\"\",\"room_id\":\"\",\"region\":\"US-W\"}"
        "],\"online_count\":2}";

    lounge_poll_resp_t *pr = calloc(1, sizeof *pr);
    assert(pr != NULL);
    assert(online_lounge_parse_poll_json(sample_json, strlen(sample_json), pr));
    assert(pr->ok == true && strcmp(pr->channel, "lobby") == 0);
    assert(strcmp(pr->announcement, "SCANLINE LOUNGE LIVE * PRESS L/R FOR CHAT") == 0);
    assert(pr->next_id == 12);
    assert(pr->message_count == 4);
    assert(pr->messages[0].kind == LOUNGE_MSG_NEWS && pr->messages[0].id == 9);
    assert(pr->messages[1].kind == LOUNGE_MSG_ROOM && strcmp(pr->messages[1].room_id, "r001") == 0);
    assert(pr->messages[2].kind == LOUNGE_MSG_INVITE && strcmp(pr->messages[2].title, "MvC") == 0);
    assert(pr->messages[3].kind == LOUNGE_MSG_CHAT && strcmp(pr->messages[3].text, "GGs!") == 0);
    assert(pr->online_count == 2);
    assert(strcmp(pr->online[0].nick, "JOEL") == 0 && strcmp(pr->online[0].status, "hosting") == 0);
    assert(strcmp(pr->online[1].nick, "CRT_KID") == 0 && strcmp(pr->online[1].region, "US-W") == 0);

    /* 2. Scrollback ring buffer (40 cap) + cursor deduplication */
    lounge_ring_t ring;
    online_lounge_ring_init(&ring, "lobby");
    int added = online_lounge_ring_merge(&ring, pr->messages, pr->message_count, pr->next_id);
    assert(added == 4 && ring.count == 4 && ring.next_id == 12);
    assert(online_lounge_ring_merge(&ring, pr->messages, pr->message_count, pr->next_id) == 0);
    assert(ring.count == 4);
    for (uint32_t id = 13; id <= 60; id++) {
        lounge_msg_t m;
        memset(&m, 0, sizeof m);
        m.id = id; m.kind = LOUNGE_MSG_CHAT;
        strcpy(m.nick, "BOT");
        snprintf(m.text, sizeof m.text, "msg %u", (unsigned)id);
        assert(online_lounge_ring_append(&ring, &m) == 1);
    }
    assert(ring.count == ONLINE_LOUNGE_MAX_MSGS);
    assert(ring.msgs[0].id == 21 && ring.msgs[39].id == 60 && ring.next_id == 60);
    free(pr);

    /* 3. Slash-command parsing & local mute filtering */
    lounge_parsed_cmd_t cmd;
    assert(online_lounge_parse_command("  hello world  ", &cmd) && cmd.kind == LOUNGE_CMD_CHAT && strcmp(cmd.arg, "hello world") == 0);
    assert(online_lounge_parse_command("/nick RetroKing", &cmd) && cmd.kind == LOUNGE_CMD_NICK && strcmp(cmd.arg, "RetroKing") == 0);
    assert(online_lounge_parse_command("/ME grabs P1", &cmd) && cmd.kind == LOUNGE_CMD_ME && strcmp(cmd.arg, "grabs P1") == 0);
    assert(online_lounge_parse_command("/invite come play", &cmd) && cmd.kind == LOUNGE_CMD_INVITE && strcmp(cmd.arg, "come play") == 0);
    assert(online_lounge_parse_command("/who", &cmd) && cmd.kind == LOUNGE_CMD_WHO);
    assert(online_lounge_parse_command("/mute Troll99", &cmd) && cmd.kind == LOUNGE_CMD_MUTE && strcmp(cmd.arg, "Troll99") == 0);
    assert(online_lounge_parse_command("/unmute Troll99", &cmd) && cmd.kind == LOUNGE_CMD_UNMUTE && strcmp(cmd.arg, "Troll99") == 0);
    assert(online_lounge_parse_command("/announce Tournament!", &cmd) && cmd.kind == LOUNGE_CMD_ANNOUNCE && strcmp(cmd.arg, "Tournament!") == 0);
    assert(online_lounge_parse_command("/bogus", &cmd) && cmd.kind == LOUNGE_CMD_UNKNOWN);
    assert(!online_lounge_parse_command("   ", &cmd));

    lounge_mute_list_t ml;
    memset(&ml, 0, sizeof ml);
    assert(online_lounge_mute_add(&ml, "Troll99"));
    assert(online_lounge_is_muted(&ml, "troll99"));
    lounge_msg_t m_troll = { .kind = LOUNGE_MSG_CHAT };
    strcpy(m_troll.nick, "TROLL99");
    lounge_msg_t m_news = { .kind = LOUNGE_MSG_NEWS };
    strcpy(m_news.nick, "TROLL99");
    assert(!online_lounge_msg_visible(&ml, &m_troll));
    assert(online_lounge_msg_visible(&ml, &m_news));
    assert(online_lounge_mute_remove(&ml, "TROLL99"));
    assert(online_lounge_msg_visible(&ml, &m_troll));

    /* 4. Interactive Lounge UI: autocomplete, chat word-wrap (Horiz & TATE), Quick-Chat, OSK, [ROOM] jump, ONLINE ping/join */
    uint32_t fb[ONLINE_W * ONLINE_H];
    online_canvas_t canvas;
    online_canvas_init(&canvas, fb, true);

    online_ui_t *ui = calloc(1, sizeof *ui);
    assert(ui != NULL);
    online_ui_init(ui, false, "USB PAD");
    online_ui_load_demo_lounge_state(ui, "lounge-chat");
    assert(ui->tab == ONLINE_TAB_CHAT);

    /* Autocomplete helper (for commands & @nick pings) */
    ui->chat_focus_history = false;
    strcpy(ui->chat_input, "/ni");
    ui->chat_cursor = 3;
    assert(online_ui_autocomplete_chat(ui));
    assert(strcmp(ui->chat_input, "/nick ") == 0);

    strcpy(ui->chat_input, "@cr");
    ui->chat_cursor = 3;
    assert(online_ui_autocomplete_chat(ui));
    assert(strcmp(ui->chat_input, "@CRT_KID ") == 0);

    int prev_cnt = ui->lobby_chat.count;
    assert(online_ui_send_chat_line(ui, "@CRT_KID GGs!", false));
    assert(ui->lobby_chat.count == prev_cnt + 1);
    assert(strcmp(ui->lobby_chat.msgs[ui->lobby_chat.count - 1].text, "@CRT_KID GGs!") == 0);

    /* Chat word-wrapping unit test: long [NEWS] & chat lines wrap cleanly without clipping */
    {
        const char *news = "v2.5.2 LIVE: Scanline Lounge chat word-wrap fix & rock-solid USB controller support \xe2\x80\x94 Check for Updates!";
        char lines[12][ONLINE_LOUNGE_TEXT_MAX];
        /* Horizontal CHAT box: line_w = 276, [NEWS] pw = 37 -> first=239, cont=268 */
        int nh = online_ui_wrap_chat_lines(news, 239, 268, lines, 12);
        assert(nh >= 2 && nh <= 4);
        assert(strstr(lines[0], "v2.5.2 LIVE:") != NULL);
        assert(strstr(lines[nh - 1], "Updates!") != NULL);
        /* Reassemble words to verify zero dropped characters */
        char joined[256] = {0};
        for (int li = 0; li < nh; li++) {
            assert(lines[li][0] != ' ');
            if (li > 0) strcat(joined, " ");
            strcat(joined, lines[li]);
        }
        assert(strcmp(joined, news) == 0);

        /* TATE CHAT box: line_w = 196, [NEWS] pw = 37 -> first=159, cont=188 */
        int nt = online_ui_wrap_chat_lines(news, 159, 188, lines, 12);
        assert(nt >= 3 && nt <= 5);
        assert(strstr(lines[0], "v2.5.2 LIVE:") != NULL);
        assert(strstr(lines[nt - 1], "Updates!") != NULL);
        joined[0] = 0;
        for (int li = 0; li < nt; li++) {
            assert(lines[li][0] != ' ');
            if (li > 0) strcat(joined, " ");
            strcat(joined, lines[li]);
        }
        assert(strcmp(joined, news) == 0);

        /* Unbreakable long token hard-breaks cleanly with zero infinite loop or loss */
        const char *longtok = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
        int nl = online_ui_wrap_chat_lines(longtok, 120, 120, lines, 12);
        assert(nl >= 3);
        size_t total_len = 0;
        for (int li = 0; li < nl; li++) total_len += strlen(lines[li]);
        assert(total_len == strlen(longtok));

        /* Very narrow first line (long prefix) cleanly moves whole first word to line 1 */
        int np = online_ui_wrap_chat_lines("SUPERMARIO WORLD", 20, 180, lines, 12);
        assert(np == 2 && lines[0][0] == 0 && strcmp(lines[1], "SUPERMARIO WORLD") == 0);
    }

    assert(online_ui_send_chat_line(ui, "/who", false));
    assert(strstr(ui->lobby_chat.msgs[ui->lobby_chat.count - 1].text, "CRT_KID") != NULL);
    assert(online_ui_send_chat_line(ui, "/mute CRT_KID", false));
    assert(online_lounge_is_muted(&ui->mute_list, "CRT_KID"));
    assert(online_ui_send_chat_line(ui, "/unmute CRT_KID", false));
    assert(!online_lounge_is_muted(&ui->mute_list, "CRT_KID"));

    /* Quick-Chat wheel (X / OK_ONE) */
    online_ui_handle_input(ui, OK_ONE, false);
    assert(ui->popup == ONLINE_POPUP_QUICKCHAT);
    prev_cnt = ui->lobby_chat.count;
    online_ui_handle_input(ui, OK_A, false);
    assert(ui->popup == ONLINE_POPUP_NONE && ui->lobby_chat.count == prev_cnt + 1);
    assert(strcmp(ui->lobby_chat.msgs[ui->lobby_chat.count - 1].text, "GGs!") == 0);

    /* 240p On-Screen Keyboard (A / OK_A): lowercase, shift uppercase, backspace, send */
    ui->chat_focus_history = false;
    ui->chat_input[0] = 0; ui->chat_cursor = 0;
    online_ui_handle_input(ui, OK_A, false);
    assert(ui->popup == ONLINE_POPUP_OSK);
    ui->osk_r = 1; ui->osk_c = 0; /* 'q' */
    online_ui_handle_input(ui, OK_A, false);
    assert(strcmp(ui->chat_input, "q") == 0);
    online_ui_handle_input(ui, OK_ONE, false); /* toggle SHIFT */
    assert(ui->osk_shift == true);
    online_ui_handle_input(ui, OK_A, false); /* 'Q' */
    assert(strcmp(ui->chat_input, "qQ") == 0);
    online_ui_handle_input(ui, OK_MINUS, false); /* DEL/backspace */
    assert(strcmp(ui->chat_input, "q") == 0);
    online_ui_handle_input(ui, OK_PLUS, false); /* SEND */
    assert(ui->popup == ONLINE_POPUP_NONE && ui->chat_input[0] == 0);

    /* Multi-line wrapped history scroll + [ROOM] jump */
    online_ui_load_demo_lounge_state(ui, "lounge-chat");
    ui->chat_focus_history = false;
    online_ui_handle_input(ui, OK_UP, false);
    assert(ui->chat_focus_history && ui->chat_sel == ui->lobby_chat.count - 1);
    for (int step = 0; step < 12; step++) online_ui_handle_input(ui, OK_UP, false);
    assert(ui->chat_sel == 0);
    online_ui_draw(ui, &canvas);
    assert_safe_bounds("lounge-chat-scrolled-top", &canvas);

    online_ui_load_demo_lounge_state(ui, "lounge-chat");
    ui->chat_focus_history = true;
    ui->chat_sel = 3; /* [ROOM] OPENED SNES: SUPER MARIO WORLD [S7M4] */
    online_ui_handle_input(ui, OK_A, false);
    assert(ui->tab == ONLINE_TAB_ROOMS && ui->room_sel == 0);
    assert(strstr(ui->toast, "SUPER MARIO WORLD") != NULL);

    online_ui_load_demo_lounge_state(ui, "lounge-online");
    ui->online_sel = 0;
    online_ui_handle_input(ui, OK_A, false);
    assert(ui->tab == ONLINE_TAB_CHAT && strcmp(ui->chat_input, "@JOEL ") == 0);

    online_ui_load_demo_lounge_state(ui, "lounge-online");
    ui->online_sel = 2; /* SHMUP97 hosting TATE DODONPACHI */
    online_ui_handle_input(ui, OK_A, false);
    assert(ui->tab == ONLINE_TAB_ROOMS && ui->sys_filter == ONLINE_SYS_TATE && online_ui_is_rot90(ui));

    /* Regression: pressing B on ROOMS or ONLINE tabs while in_room returns to WAITING (no ghost room!) */
    online_ui_load_demo_lounge_state(ui, "lounge-rooms");
    ui->in_room = true;
    ui->exit_requested = false;
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ROOMS;
    online_ui_handle_input(ui, OK_B, false);
    assert(ui->screen == ONLINE_SCR_WAITING && ui->exit_requested == false);

    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ONLINE;
    online_ui_handle_input(ui, OK_B, false);
    assert(ui->screen == ONLINE_SCR_WAITING && ui->exit_requested == false);

    ui->in_room = false;
    ui->screen = ONLINE_SCR_LOBBIES;
    ui->tab = ONLINE_TAB_ONLINE;
    online_ui_handle_input(ui, OK_B, false);
    assert(ui->exit_requested == true);
    ui->exit_requested = false;

    /* 5. Strict 16px CRT safe-border overscan audit across ALL Horizontal AND TATE Lounge screens & modals */
    static const char *const horiz_modes[] = {
        "lounge-rooms", "lounge-chat", "lounge-quickchat", "lounge-osk", "lounge-online", "lounge-room-jump"
    };
    for (size_t i = 0; i < sizeof horiz_modes / sizeof horiz_modes[0]; i++) {
        online_ui_load_demo_lounge_state(ui, horiz_modes[i]);
        online_ui_draw(ui, &canvas);
        assert(canvas.rot90 == false);
        assert_safe_bounds(horiz_modes[i], &canvas);
    }

    static const char *const tate_modes[] = {
        "tate-lounge-rooms", "tate-lounge-chat", "tate-lounge-quickchat", "tate-lounge-osk", "tate-lounge-online"
    };
    for (size_t i = 0; i < sizeof tate_modes / sizeof tate_modes[0]; i++) {
        online_ui_load_demo_lounge_state(ui, tate_modes[i]);
        online_ui_draw(ui, &canvas);
        assert(canvas.rot90 == true);
        assert_tate_safe_bounds(tate_modes[i], &canvas);
    }

    online_ui_free(ui);
    free(ui);
    puts("[PASS] Scanline Lounge v1 JSON, ring buffer, IRC cmds, mute, chat wrap, Quick-Chat, OSK, [ROOM] jump & Horiz/TATE 16px safe bounds");
}

int main(void)
{
    test_ed25519_rfc8032();
    test_identity_profile_and_rom_matching();
    test_ips_bps_soft_patch_and_discovery();
    test_fceugx_launch_handoff();
    test_ui_overscan_and_navigation();
    test_stage6_clean_library_mods_and_popups();
    test_snes_stage1_roms_patches_handoff_and_ui();
    test_genesis_stage1_roms_patches_handoff_and_ui();
    test_arcade_tate_stage1_roms_handoff_and_ui();
    test_tate_online_and_dynamic_pills();
    test_offline_large_bps_and_offline_diag();
    test_locked_host_and_over_512_roms();
    test_lounge_v1_client_irc_and_240p_ui();
    puts("ALL SCANLINE ONLINE NES + SNES + GENESIS + ARCADE + TATE + LOUNGE UNIT TESTS PASSED");
    return 0;
}
