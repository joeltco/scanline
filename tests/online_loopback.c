/*
 * Live Stage 1 + Stage 2 C client loopback integration test.
 * Connects TWO real C Wii clients (Host JOEL + Guest CRT_KID) over HTTP to the
 * running Stage 1 Node.js lobby server and exercises the full end-to-end flow:
 *   health -> Ed25519 auth -> PUT profile -> friends -> create room -> list rooms ->
 *   ROM SHA-256 mismatch (409) -> ROM SHA-256 match join -> both ready ->
 *   launch block -> FCEUGX argv/cfg handoff -> kick & leave!
 */
#include "../source/online_client.h"
#include "../source/online_patch.h"
#include "../source/online_store.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    assert(argc == 11);
    const char *server_url = argv[1];
    const char *rom_path = argv[2];
    const char *snes_sfc_path = argv[3];
    const char *snes_smc_path = argv[4];
    const char *gen_md_path = argv[5];
    const char *gen_smd_path = argv[6];
    const char *arc_cps2_path = argv[7];
    const char *arc_neo_path = argv[8];
    const char *tate_fba_path = argv[9];
    const char *tate_mame_path = argv[10];

    char rom_sha[65];
    assert(online_rom_hash_file(rom_path, rom_sha, NULL));
    printf("Hashed test NES ROM: %s\n", rom_sha);

    uint8_t seed_host[32], seed_guest[32];
    for (int i = 0; i < 32; i++) {
        seed_host[i]  = (uint8_t)(0x10 + i);
        seed_guest[i] = (uint8_t)(0x80 + i);
    }

    online_identity_t id_host, id_guest;
    assert(online_identity_load_or_create(&id_host, NULL, seed_host));
    assert(online_identity_load_or_create(&id_guest, NULL, seed_guest));

    online_profile_t prof_host, prof_guest;
    online_profile_defaults(&prof_host);
    online_profile_defaults(&prof_guest);

    online_client_t host, guest;
    assert(online_client_init(&host, server_url));
    assert(online_client_init(&guest, server_url));

    /* 1. Health check */
    online_health_t h;
    assert(online_client_health(&host, &h));
    assert(h.ok && h.relay_udp_port > 0);
    printf("[1/7] GET /v1/health ok (relay=%s:%u rtt=%dms)\n",
           h.relay_host, (unsigned)h.relay_udp_port, h.rtt_ms);

    /* 2. Ed25519 challenge-response auth against Node.js crypto.verify */
    assert(online_client_auth(&host, &id_host, &prof_host));
    assert(online_client_auth(&guest, &id_guest, &prof_guest));
    assert(strlen(host.access_token) == 64 && strlen(guest.access_token) == 64);

    strcpy(prof_host.tag, "JOEL");
    prof_host.color = ONLINE_COLOR_GOLD;
    prof_host.icon = ONLINE_ICON_CRT;
    prof_host.region = ONLINE_REGION_USE;
    assert(online_client_put_profile(&host, &prof_host));
    assert(strncmp(prof_host.handle, "JOEL#", 5) == 0);

    strcpy(prof_guest.tag, "CRT_KID");
    prof_guest.color = ONLINE_COLOR_CYAN;
    prof_guest.icon = ONLINE_ICON_PAD;
    prof_guest.region = ONLINE_REGION_USE;
    assert(online_client_put_profile(&guest, &prof_guest));
    assert(strncmp(prof_guest.handle, "CRT_KID#", 8) == 0);
    printf("[2/7] Ed25519 auth & profile update ok: %s & %s\n",
           prof_host.handle, prof_guest.handle);

    /* 3. Friends + heartbeat */
    assert(online_client_add_friend(&host, prof_guest.handle));
    online_friend_t friends[8];
    int fcnt = 0;
    assert(online_client_list_friends(&host, friends, 8, &fcnt));
    assert(fcnt == 1 && strcmp(friends[0].handle, prof_guest.handle) == 0);
    assert(online_client_heartbeat(&host));
    printf("[3/7] Friends & presence heartbeat ok (%s status=%s)\n",
           friends[0].handle, friends[0].status);

    /* 4. Host creates public NES room (FCEUGX) */
    online_create_room_req_t req;
    memset(&req, 0, sizeof req);
    strcpy(req.visibility, "public");
    strcpy(req.title, "Contra");
    strcpy(req.rom_sha256, rom_sha);
    strcpy(req.region, "US-E");
    strcpy(req.video_timing, "ntsc");
    strcpy(req.mode, "lockstep");
    req.delay = 2;

    online_room_detail_t host_room;
    assert(online_client_create_room(&host, &req, &host_room));
    assert(strlen(host_room.code) == 4);
    assert(strcmp(host_room.system, "nes") == 0 && strcmp(host_room.engine, "fceugx") == 0);
    printf("[4/7] Host created room code=%s id=%s\n", host_room.code, host_room.id);

    /* 5. Guest lists rooms, gets 409 on wrong ROM SHA-256, then joins with real SHA-256 */
    online_room_summary_t rooms[8];
    int rcnt = 0;
    assert(online_client_list_rooms(&guest, rooms, 8, &rcnt));
    assert(rcnt == 1 && strcmp(rooms[0].code, host_room.code) == 0);
    assert(strcmp(rooms[0].rom_sha256, rom_sha) == 0);

    online_room_detail_t guest_room;
    online_join_mismatch_t mm;
    const char *wrong_sha = "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff";
    assert(!online_client_join_room(&guest, host_room.code, true, wrong_sha, &guest_room, &mm));
    assert(guest.last_status == 409 && mm.is_mismatch);
    assert(strcmp(mm.expected_rom_sha256, rom_sha) == 0);

    assert(online_client_join_room(&guest, host_room.code, true, rom_sha, &guest_room, &mm));
    assert(guest_room.player_count == 2);
    printf("[5/7] Guest ROM mismatch 409 & matching join ok (2/2 players)\n");

    /* 6. Both Ready -> launching -> private UDP launch blocks -> FCEUGX handoff */
    assert(online_client_set_ready(&host, host_room.id, true, &host_room));
    assert(!host_room.has_launch);
    assert(online_client_set_ready(&guest, host_room.id, true, &guest_room));
    assert(guest_room.has_launch);
    assert(guest_room.launch.slot == 1 && strcmp(guest_room.launch.role, "guest") == 0);

    assert(online_client_get_room(&host, host_room.id, &host_room));
    assert(host_room.has_launch);
    assert(host_room.launch.slot == 0 && strcmp(host_room.launch.role, "host") == 0);
    assert(host_room.launch.session_id == guest_room.launch.session_id);
    assert(strcmp(host_room.launch.udp_token, guest_room.launch.udp_token) != 0);

    char ip[64];
    assert(online_client_resolve_ipv4(host_room.launch.relay_host, ip, sizeof ip));
    command_t cmd_host, cmd_guest;
    assert(online_build_fceugx_command(&cmd_host, rom_path, &host_room.launch, ip));
    assert(online_build_fceugx_command(&cmd_guest, rom_path, &guest_room.launch, ip));
    assert(strcmp(cmd_host.bytes, "sd:/apps/fceugx/boot.dol") == 0);
    assert(strcmp(cmd_guest.bytes, "sd:/apps/fceugx/boot.dol") == 0);
    printf("[6/7] Ready->Launch->FCEUGX handoff ok (session=%u relay=%s:%u)\n",
           (unsigned)host_room.launch.session_id, ip, (unsigned)host_room.launch.relay_udp_port);

    /* 7. Kick & Leave */
    assert(online_client_kick(&host, host_room.id, 1, &host_room));
    assert(host_room.player_count == 1 && strcmp(host_room.state, "waiting") == 0);
    assert(online_client_leave(&host, host_room.id));
    printf("[7/8] Host kick & leave ok\n");

    /* 8. Stage 5 Modded Room: IPS soft-patch, ALL/CLASSIC/MODDED filter, ephemeral Host->Guest patch relay */
    const uint8_t synth_ips[] = {
        'P','A','T','C','H',
        0x00, 0x00, 0x10, 0x00, 0x04, 0xca, 0xfe, 0xba, 0xbe,
        0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x08, 0x5a,
        'E','O','F'
    };
    online_patch_ensure_dirs();
    assert(online_patch_write_file("sd:/patches/nes/SYNTH_COOP.IPS", synth_ips, sizeof synth_ips));

    char base_sha[65], patch_sha[65], patched_sha[65];
    online_patch_info_t pinfo;
    assert(online_patch_compute_hashes(rom_path, "sd:/patches/nes/SYNTH_COOP.IPS",
                                       base_sha, patch_sha, patched_sha, &pinfo));
    assert(strcmp(base_sha, rom_sha) == 0 && strcmp(patched_sha, rom_sha) != 0);

    online_create_room_req_t mreq;
    memset(&mreq, 0, sizeof mreq);
    strcpy(mreq.visibility, "public");
    strcpy(mreq.title, "Synth Co-op Mod");
    strcpy(mreq.rom_sha256, patched_sha);
    strcpy(mreq.base_rom_sha256, base_sha);
    mreq.is_modded = true;
    mreq.patch.present = true;
    strcpy(mreq.patch.name, "SYNTH_COOP.IPS");
    strcpy(mreq.patch.format, "ips");
    mreq.patch.size = (uint32_t)sizeof synth_ips;
    strcpy(mreq.patch.sha256, patch_sha);
    strcpy(mreq.region, "US-E");
    strcpy(mreq.video_timing, "ntsc");
    strcpy(mreq.mode, "rollback");
    mreq.delay = 2;

    online_room_detail_t mod_room;
    assert(online_client_create_room(&host, &mreq, &mod_room));
    assert(mod_room.is_modded && mod_room.patch.present && !mod_room.patch.available);

    /* Reject uploading a fake non-patch (ROM bytes) */
    uint8_t *raw_rom = NULL;
    size_t raw_rom_len = 0;
    assert(online_rom_read_bytes(rom_path, &raw_rom, &raw_rom_len));
    assert(!online_client_upload_room_patch(&host, mod_room.id, raw_rom, raw_rom_len, NULL));
    assert(host.last_status == 400);
    free(raw_rom);

    /* Stage valid IPS patch ephemerally in server RAM */
    assert(online_client_upload_room_patch(&host, mod_room.id, synth_ips, sizeof synth_ips, &mod_room));
    assert(mod_room.patch.available);

    /* Verify CLASSIC vs MODDED lobby filtering */
    int cnt_classic = 0, cnt_modded = 0;
    assert(online_client_list_rooms_filtered(&guest, "classic", rooms, 8, &cnt_classic));
    assert(cnt_classic == 0);
    assert(online_client_list_rooms_filtered(&guest, "modded", rooms, 8, &cnt_modded));
    assert(cnt_modded == 1 && rooms[0].is_modded && rooms[0].patch.available);

    /* Guest with matching clean base_rom_sha256 joins Waiting Room (patch_synced=false) */
    online_room_detail_t gmod;
    assert(online_client_join_room_ex(&guest, mod_room.id, false, NULL, base_sha, &gmod, &mm));
    assert(gmod.player_count == 2 && !gmod.players[1].patch_synced);

    /* Guest cannot ready before downloading & verifying patch */
    assert(!online_client_set_ready(&guest, mod_room.id, true, &gmod));
    assert(guest.last_status == 409);

    /* Guest downloads ephemeral patch, validates IPS + SHA-256, applies in RAM, confirms! */
    uint8_t dl_buf[4096];
    size_t dl_len = 0;
    assert(online_client_download_room_patch(&guest, mod_room.id, dl_buf, sizeof dl_buf, &dl_len));
    assert(dl_len == sizeof synth_ips && memcmp(dl_buf, synth_ips, sizeof synth_ips) == 0);

    online_patch_info_t dl_info;
    assert(online_patch_validate(dl_buf, dl_len, &dl_info));
    assert(strcmp(dl_info.sha256, patch_sha) == 0);

    uint8_t *g_base = NULL, *g_patched = NULL;
    size_t g_base_len = 0, g_patched_len = 0;
    char g_base_sha[65], g_patch_sha[65], g_patched_sha[65];
    assert(online_rom_read_bytes(rom_path, &g_base, &g_base_len));
    assert(online_patch_apply(g_base, g_base_len, dl_buf, dl_len,
                              &g_patched, &g_patched_len, g_base_sha, g_patch_sha, g_patched_sha));
    free(g_base);
    free(g_patched);
    assert(strcmp(g_base_sha, base_sha) == 0 && strcmp(g_patched_sha, patched_sha) == 0);

    /* Verify stock ROM on disk is completely unchanged */
    char disk_after[65];
    assert(online_rom_hash_file(rom_path, disk_after, NULL));
    assert(strcmp(disk_after, rom_sha) == 0);

    /* Confirm patched ROM SHA-256 -> server marks synced AND purges ephemeral RAM copy */
    assert(online_client_confirm_room_patch(&guest, mod_room.id, g_patched_sha, &gmod));
    assert(!gmod.patch.available && gmod.players[1].patch_synced);
    assert(!online_client_download_room_patch(&guest, mod_room.id, dl_buf, sizeof dl_buf, &dl_len));
    assert(guest.last_status == 404);

    /* Both ready -> launch tokens with patched rom_sha256 -> FCEUGX --patch= handoff! */
    assert(online_client_set_ready(&host, mod_room.id, true, &mod_room));
    assert(online_client_set_ready(&guest, mod_room.id, true, &gmod));
    assert(gmod.has_launch && gmod.launch.is_modded);
    assert(strcmp(gmod.launch.rom_sha256, patched_sha) == 0);
    strcpy(gmod.launch.patch_path, "sd:/menu240/netplay_temp.ips");
    gmod.launch.patch_is_temp = true;
    command_t cmd_mod_guest;
    assert(online_build_fceugx_command(&cmd_mod_guest, rom_path, &gmod.launch, ip));
    assert(cmd_mod_guest.count == 19);
    assert(online_client_leave(&host, mod_room.id));
    printf("[8/10] Stage 5 NES Modded room + ephemeral Host->Guest patch relay + FCEUGX handoff ok\n");

    /* 9. SNES Stage 1 Classic Room: .sfc == headered .smc SHA-256, ?system=all|nes|snes, SNES9XGX handoff */
    char snes_sfc_sha[65], snes_smc_sha[65];
    uint32_t snes_sz1 = 0, snes_sz2 = 0;
    assert(online_rom_hash_file_for_core(SNES, snes_sfc_path, snes_sfc_sha, &snes_sz1));
    assert(online_rom_hash_file_for_core(SNES, snes_smc_path, snes_smc_sha, &snes_sz2));
    assert(snes_sz1 == 8192 && snes_sz2 == 8192);
    assert(strcmp(snes_sfc_sha, snes_smc_sha) == 0);

    online_create_room_req_t sreq;
    memset(&sreq, 0, sizeof sreq);
    strcpy(sreq.visibility, "public");
    strcpy(sreq.system, "snes");
    strcpy(sreq.engine, "snes9xgx");
    strcpy(sreq.title, "Super Mario World");
    strcpy(sreq.rom_sha256, snes_sfc_sha);
    strcpy(sreq.region, "US-E");
    strcpy(sreq.video_timing, "ntsc");
    strcpy(sreq.mode, "lockstep");
    sreq.delay = 2;

    online_room_detail_t snes_host_rm, snes_guest_rm;
    assert(online_client_create_room(&host, &sreq, &snes_host_rm));
    assert(strcmp(snes_host_rm.system, "snes") == 0);
    assert(strcmp(snes_host_rm.engine, "snes9xgx") == 0);
    assert(snes_host_rm.input_bytes == 2);

    /* System filter check: ?system=nes returns 0, ?system=snes returns 1, ?system=all returns 1 */
    int c_nes = 0, c_snes = 0, c_all = 0;
    assert(online_client_list_rooms_ex(&guest, "nes", "all", rooms, 8, &c_nes) && c_nes == 0);
    assert(online_client_list_rooms_ex(&guest, "snes", "all", rooms, 8, &c_snes) && c_snes == 1);
    assert(strcmp(rooms[0].system, "snes") == 0 && strcmp(rooms[0].engine, "snes9xgx") == 0);
    assert(online_client_list_rooms_ex(&guest, "all", "all", rooms, 8, &c_all) && c_all == 1);

    /* Guest joins using headered .smc SHA-256 (stripped to match host's headerless .sfc!) */
    assert(online_client_join_room(&guest, snes_host_rm.code, true, snes_smc_sha, &snes_guest_rm, &mm));
    assert(snes_guest_rm.player_count == 2);
    assert(online_client_set_ready(&host, snes_host_rm.id, true, &snes_host_rm));
    assert(online_client_set_ready(&guest, snes_host_rm.id, true, &snes_guest_rm));
    assert(snes_guest_rm.has_launch && snes_guest_rm.launch.input_bytes == 2);
    assert(strcmp(snes_guest_rm.launch.system, "snes") == 0);
    assert(strcmp(snes_guest_rm.launch.engine, "snes9xgx") == 0);

    command_t cmd_snes_guest;
    assert(online_build_netplay_command(&cmd_snes_guest, snes_smc_path, &snes_guest_rm.launch, ip));
    assert(strcmp(cmd_snes_guest.bytes, "sd:/apps/snes9xgx/boot.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, snes_smc_path, &snes_guest_rm.launch, ip));
    assert(online_client_leave(&host, snes_host_rm.id));
    printf("[9/10] SNES Classic room + .sfc/.smc 512B header match + system filter + SNES9XGX handoff ok\n");

    /* 10. SNES Stage 1 Modded Room: IPS patch in sd:/patches/snes/, ephemeral Host->Guest relay, SNES9XGX --patch= */
    const uint8_t snes_ips[] = {
        'P','A','T','C','H',
        0x00, 0x00, 0x40, 0x00, 0x04, 0x16, 0xb1, 0x7c, 0x0d,
        'E','O','F'
    };
    assert(online_patch_write_file("sd:/patches/snes/SMW_COOP.IPS", snes_ips, sizeof snes_ips));
    char sb_sha[65], sp_sha[65], sp_rom_sha[65];
    assert(online_patch_compute_hashes_for_core(SNES, snes_sfc_path,
                                                "sd:/patches/snes/SMW_COOP.IPS",
                                                sb_sha, sp_sha, sp_rom_sha, NULL));
    assert(strcmp(sb_sha, snes_sfc_sha) == 0 && strcmp(sp_rom_sha, snes_sfc_sha) != 0);

    online_create_room_req_t smreq;
    memset(&smreq, 0, sizeof smreq);
    strcpy(smreq.visibility, "public");
    strcpy(smreq.system, "snes");
    strcpy(smreq.engine, "snes9xgx");
    strcpy(smreq.title, "SMW Co-op Mod");
    strcpy(smreq.rom_sha256, sp_rom_sha);
    strcpy(smreq.base_rom_sha256, sb_sha);
    smreq.is_modded = true;
    smreq.patch.present = true;
    strcpy(smreq.patch.name, "SMW_COOP.IPS");
    strcpy(smreq.patch.format, "ips");
    smreq.patch.size = (uint32_t)sizeof snes_ips;
    strcpy(smreq.patch.sha256, sp_sha);
    strcpy(smreq.region, "US-E");
    strcpy(smreq.video_timing, "ntsc");
    strcpy(smreq.mode, "lockstep");
    smreq.delay = 2;

    online_room_detail_t smod_rm, gsmod_rm;
    assert(online_client_create_room(&host, &smreq, &smod_rm));
    assert(online_client_upload_room_patch(&host, smod_rm.id, snes_ips, sizeof snes_ips, &smod_rm));
    assert(smod_rm.patch.available);

    assert(online_client_join_room_ex(&guest, smod_rm.id, false, NULL, snes_smc_sha, &gsmod_rm, &mm));
    assert(gsmod_rm.player_count == 2 && !gsmod_rm.players[1].patch_synced);

    dl_len = 0;
    assert(online_client_download_room_patch(&guest, smod_rm.id, dl_buf, sizeof dl_buf, &dl_len));
    assert(dl_len == sizeof snes_ips && memcmp(dl_buf, snes_ips, sizeof snes_ips) == 0);

    /* Guest applies downloaded patch to canonical headerless view of its headered .smc ROM */
    uint8_t *gs_base = NULL, *gs_patched = NULL;
    size_t gs_base_len = 0, gs_patched_len = 0;
    char gs_bsha[65], gs_psha[65], gs_rsha[65];
    assert(online_rom_read_canonical_for_core(SNES, snes_smc_path, &gs_base, &gs_base_len, NULL));
    assert(online_patch_apply(gs_base, gs_base_len, dl_buf, dl_len,
                              &gs_patched, &gs_patched_len, gs_bsha, gs_psha, gs_rsha));
    free(gs_base);
    free(gs_patched);
    assert(strcmp(gs_bsha, sb_sha) == 0 && strcmp(gs_rsha, sp_rom_sha) == 0);

    assert(online_client_confirm_room_patch(&guest, smod_rm.id, gs_rsha, &gsmod_rm));
    assert(!gsmod_rm.patch.available && gsmod_rm.players[1].patch_synced);
    assert(online_client_set_ready(&host, smod_rm.id, true, &smod_rm));
    assert(online_client_set_ready(&guest, smod_rm.id, true, &gsmod_rm));
    assert(gsmod_rm.has_launch && gsmod_rm.launch.is_modded);
    strcpy(gsmod_rm.launch.patch_path, "sd:/menu240/netplay_temp.ips");
    gsmod_rm.launch.patch_is_temp = true;

    command_t cmd_snes_mod;
    assert(online_build_snes9xgx_command(&cmd_snes_mod, snes_smc_path, &gsmod_rm.launch, ip));
    assert(cmd_snes_mod.count == 19);
    assert(strcmp(cmd_snes_mod.bytes, "sd:/apps/snes9xgx/boot.dol") == 0);
    assert(online_client_leave(&host, smod_rm.id));
    printf("[10/12] SNES Modded room + ephemeral patch relay + SNES9XGX --patch= handoff ok\n");

    /* 11. Genesis Stage 1 Classic Room: .md vs interleaved .smd canonical SHA-256 parity + ?system=genesis + GenPlusGX handoff */
    char gen_md_sha[65], gen_smd_sha[65];
    uint32_t gen_md_sz = 0, gen_smd_sz = 0;
    assert(online_rom_hash_file_for_core(GENESIS, gen_md_path, gen_md_sha, &gen_md_sz));
    assert(online_rom_hash_file_for_core(GENESIS, gen_smd_path, gen_smd_sha, &gen_smd_sz));
    assert(gen_md_sz == gen_smd_sz && strcmp(gen_md_sha, gen_smd_sha) == 0);

    online_create_room_req_t greq;
    memset(&greq, 0, sizeof greq);
    strcpy(greq.visibility, "public");
    strcpy(greq.system, "genesis");
    strcpy(greq.engine, "genplus-gx");
    strcpy(greq.title, "Sonic The Hedgehog 2");
    strcpy(greq.rom_sha256, gen_md_sha);
    strcpy(greq.region, "US-E");
    strcpy(greq.video_timing, "ntsc");
    strcpy(greq.mode, "lockstep");
    greq.delay = 2;

    online_room_detail_t gen_host_rm, gen_guest_rm;
    assert(online_client_create_room(&host, &greq, &gen_host_rm));
    assert(strcmp(gen_host_rm.system, "genesis") == 0);
    assert(strcmp(gen_host_rm.engine, "genplus-gx") == 0);
    assert(gen_host_rm.input_bytes == 2);

    /* System filter check: ?system=nes returns 0, ?system=snes returns 0, ?system=genesis returns 1, ?system=all returns 1 */
    int c_gn_nes = 0, c_gn_snes = 0, c_gn_gen = 0, c_gn_all = 0;
    assert(online_client_list_rooms_ex(&guest, "nes", "all", rooms, 8, &c_gn_nes) && c_gn_nes == 0);
    assert(online_client_list_rooms_ex(&guest, "snes", "all", rooms, 8, &c_gn_snes) && c_gn_snes == 0);
    assert(online_client_list_rooms_ex(&guest, "genesis", "all", rooms, 8, &c_gn_gen) && c_gn_gen == 1);
    assert(strcmp(rooms[0].system, "genesis") == 0 && strcmp(rooms[0].engine, "genplus-gx") == 0);
    assert(online_client_list_rooms_ex(&guest, "all", "all", rooms, 8, &c_gn_all) && c_gn_all == 1);

    /* Guest joins using interleaved .smd SHA-256 (deinterleaved & stripped to match host's .md!) */
    assert(online_client_join_room(&guest, gen_host_rm.code, true, gen_smd_sha, &gen_guest_rm, &mm));
    assert(gen_guest_rm.player_count == 2);
    assert(online_client_set_ready(&host, gen_host_rm.id, true, &gen_host_rm));
    assert(online_client_set_ready(&guest, gen_host_rm.id, true, &gen_guest_rm));
    assert(gen_guest_rm.has_launch && gen_guest_rm.launch.input_bytes == 2);
    assert(strcmp(gen_guest_rm.launch.system, "genesis") == 0);
    assert(strcmp(gen_guest_rm.launch.engine, "genplus-gx") == 0);

    command_t cmd_gen_guest;
    assert(online_build_netplay_command(&cmd_gen_guest, gen_smd_path, &gen_guest_rm.launch, ip));
    assert(strcmp(cmd_gen_guest.bytes, "sd:/apps/genplus-gx/boot.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, gen_smd_path, &gen_guest_rm.launch, ip));
    assert(online_client_leave(&host, gen_host_rm.id));
    printf("[11/12] Genesis Classic room + .md/.smd canonical match + system filter + GenPlusGX handoff ok\n");

    /* 12. Genesis Stage 1 Modded Room: IPS patch in sd:/patches/genesis/, ephemeral Host->Guest relay, GenPlusGX --patch= */
    const uint8_t gen_ips[] = {
        'P','A','T','C','H',
        0x00, 0x02, 0x00, 0x00, 0x04, 0x5e, 0x6a, 0x16, 0xbe,
        'E','O','F'
    };
    assert(online_patch_write_file("sd:/patches/genesis/SONIC2_COOP.IPS", gen_ips, sizeof gen_ips));
    char gb_sha[65], gp_sha[65], gp_rom_sha[65];
    assert(online_patch_compute_hashes_for_core(GENESIS, gen_md_path,
                                                "sd:/patches/genesis/SONIC2_COOP.IPS",
                                                gb_sha, gp_sha, gp_rom_sha, NULL));
    assert(strcmp(gb_sha, gen_md_sha) == 0 && strcmp(gp_rom_sha, gen_md_sha) != 0);

    online_create_room_req_t gmreq;
    memset(&gmreq, 0, sizeof gmreq);
    strcpy(gmreq.visibility, "public");
    strcpy(gmreq.system, "genesis");
    strcpy(gmreq.engine, "genplus-gx");
    strcpy(gmreq.title, "Sonic 2 Co-op Mod");
    strcpy(gmreq.rom_sha256, gp_rom_sha);
    strcpy(gmreq.base_rom_sha256, gb_sha);
    gmreq.is_modded = true;
    gmreq.patch.present = true;
    strcpy(gmreq.patch.name, "SONIC2_COOP.IPS");
    strcpy(gmreq.patch.format, "ips");
    gmreq.patch.size = (uint32_t)sizeof gen_ips;
    strcpy(gmreq.patch.sha256, gp_sha);
    strcpy(gmreq.region, "US-E");
    strcpy(gmreq.video_timing, "ntsc");
    strcpy(gmreq.mode, "lockstep");
    gmreq.delay = 2;

    online_room_detail_t gmod_rm, ggmod_rm;
    assert(online_client_create_room(&host, &gmreq, &gmod_rm));
    assert(online_client_upload_room_patch(&host, gmod_rm.id, gen_ips, sizeof gen_ips, &gmod_rm));
    assert(gmod_rm.patch.available);

    assert(online_client_join_room_ex(&guest, gmod_rm.id, false, NULL, gen_smd_sha, &ggmod_rm, &mm));
    assert(ggmod_rm.player_count == 2 && !ggmod_rm.players[1].patch_synced);

    dl_len = 0;
    assert(online_client_download_room_patch(&guest, gmod_rm.id, dl_buf, sizeof dl_buf, &dl_len));
    assert(dl_len == sizeof gen_ips && memcmp(dl_buf, gen_ips, sizeof gen_ips) == 0);

    /* Guest applies downloaded patch to canonical view of its interleaved .smd ROM */
    uint8_t *gg_base = NULL, *gg_patched = NULL;
    size_t gg_base_len = 0, gg_patched_len = 0;
    char gg_bsha[65], gg_psha[65], gg_rsha[65];
    assert(online_rom_read_canonical_for_core(GENESIS, gen_smd_path, &gg_base, &gg_base_len, NULL));
    assert(online_patch_apply(gg_base, gg_base_len, dl_buf, dl_len,
                              &gg_patched, &gg_patched_len, gg_bsha, gg_psha, gg_rsha));
    free(gg_base);
    free(gg_patched);
    assert(strcmp(gg_bsha, gb_sha) == 0 && strcmp(gg_rsha, gp_rom_sha) == 0);

    assert(online_client_confirm_room_patch(&guest, gmod_rm.id, gg_rsha, &ggmod_rm));
    assert(!ggmod_rm.patch.available && ggmod_rm.players[1].patch_synced);
    assert(online_client_set_ready(&host, gmod_rm.id, true, &gmod_rm));
    assert(online_client_set_ready(&guest, gmod_rm.id, true, &ggmod_rm));
    assert(ggmod_rm.has_launch && ggmod_rm.launch.is_modded);
    strcpy(ggmod_rm.launch.patch_path, "sd:/menu240/netplay_temp.ips");
    ggmod_rm.launch.patch_is_temp = true;

    command_t cmd_gen_mod;
    assert(online_build_genplusgx_command(&cmd_gen_mod, gen_smd_path, &ggmod_rm.launch, ip));
    assert(cmd_gen_mod.count == 19);
    assert(strcmp(cmd_gen_mod.bytes, "sd:/apps/genplus-gx/boot.dol") == 0);
    assert(online_client_leave(&host, gmod_rm.id));
    printf("[12/14] Genesis Modded room + ephemeral patch relay + GenPlusGX --patch= handoff ok\n");

    /* 13. Arcade Horizontal Room (CPS2) + ?system=all|nes|snes|genesis|arcade|tate + RetroArch Arcade DOL handoff */
    char cps2_sha[65], neo_sha[65], ddp_sha[65], esp_sha[65];
    assert(online_rom_hash_file_for_core(ARCADE, arc_cps2_path, cps2_sha, NULL));
    assert(online_rom_hash_file_for_core(ARCADE, arc_neo_path, neo_sha, NULL));
    assert(online_rom_hash_file_for_core(ARCADE_TATE, tate_fba_path, ddp_sha, NULL));
    assert(online_rom_hash_file_for_core(ARCADE_TATE, tate_mame_path, esp_sha, NULL));

    online_create_room_req_t areq;
    memset(&areq, 0, sizeof areq);
    strcpy(areq.visibility, "public");
    strcpy(areq.system, "arcade");
    strcpy(areq.engine, "fbalpha2012_cps2");
    strcpy(areq.orientation, "horizontal");
    strcpy(areq.title, "Marvel vs Capcom");
    strcpy(areq.rom_sha256, cps2_sha);
    strcpy(areq.region, "US-E");
    strcpy(areq.video_timing, "ntsc");
    strcpy(areq.mode, "lockstep");
    areq.delay = 2;

    online_room_detail_t arc_host_rm, arc_guest_rm;
    assert(online_client_create_room(&host, &areq, &arc_host_rm));
    assert(strcmp(arc_host_rm.system, "arcade") == 0);
    assert(strcmp(arc_host_rm.engine, "fbalpha2012_cps2") == 0);
    assert(strcmp(arc_host_rm.orientation, "horizontal") == 0);
    assert(arc_host_rm.input_bytes == 2);

    int c_a_nes = 0, c_a_arc = 0, c_a_tate = 0, c_a_all = 0;
    assert(online_client_list_rooms_ex(&guest, "nes", "all", rooms, 8, &c_a_nes) && c_a_nes == 0);
    assert(online_client_list_rooms_ex(&guest, "arcade", "all", rooms, 8, &c_a_arc) && c_a_arc == 1);
    assert(strcmp(rooms[0].engine, "fbalpha2012_cps2") == 0);
    assert(online_client_list_rooms_ex(&guest, "tate", "all", rooms, 8, &c_a_tate) && c_a_tate == 0);
    assert(online_client_list_rooms_ex(&guest, "all", "all", rooms, 8, &c_a_all) && c_a_all == 1);

    /* Wrong ZIP SHA -> 409 rom_mismatch, then exact ZIP SHA -> 200 */
    assert(!online_client_join_room(&guest, arc_host_rm.code, true, neo_sha, &arc_guest_rm, &mm));
    assert(guest.last_status == 409 && mm.is_mismatch);
    assert(strcmp(mm.expected_rom_sha256, cps2_sha) == 0);

    assert(online_client_join_room(&guest, arc_host_rm.code, true, cps2_sha, &arc_guest_rm, &mm));
    assert(online_client_set_ready(&host, arc_host_rm.id, true, &arc_host_rm));
    assert(online_client_set_ready(&guest, arc_host_rm.id, true, &arc_guest_rm));
    assert(arc_guest_rm.has_launch && arc_guest_rm.launch.input_bytes == 2);
    assert(strcmp(arc_guest_rm.launch.orientation, "horizontal") == 0);

    command_t cmd_arc;
    assert(online_build_netplay_command(&cmd_arc, arc_cps2_path, &arc_guest_rm.launch, ip));
    assert(strcmp(cmd_arc.bytes, "sd:/apps/retroarch-arcade/fbalpha2012_cps2_libretro_wii.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, arc_cps2_path, &arc_guest_rm.launch, ip));
    assert(online_client_leave(&host, arc_host_rm.id));
    printf("[13/14] Arcade Horizontal (CPS2) room + ZIP SHA-256 + system filter + RetroArch DOL handoff ok\n");

    /* 14. TATE Vertical Arcade Room (MAME 2003-Plus) + ?system=tate + RetroArch TATE DOL handoff */
    online_create_room_req_t treq;
    memset(&treq, 0, sizeof treq);
    strcpy(treq.visibility, "public");
    strcpy(treq.system, "tate");
    strcpy(treq.engine, "mame2003_plus");
    strcpy(treq.orientation, "tate");
    strcpy(treq.title, "ESP Ra.De.");
    strcpy(treq.rom_sha256, esp_sha);
    strcpy(treq.region, "US-E");
    strcpy(treq.video_timing, "ntsc");
    strcpy(treq.mode, "lockstep");
    treq.delay = 2;

    online_room_detail_t tate_host_rm, tate_guest_rm;
    assert(online_client_create_room(&host, &treq, &tate_host_rm));
    assert(strcmp(tate_host_rm.system, "tate") == 0);
    assert(strcmp(tate_host_rm.engine, "mame2003_plus") == 0);
    assert(strcmp(tate_host_rm.orientation, "tate") == 0);
    assert(tate_host_rm.input_bytes == 2);

    assert(online_client_list_rooms_ex(&guest, "arcade", "all", rooms, 8, &c_a_arc) && c_a_arc == 0);
    assert(online_client_list_rooms_ex(&guest, "tate", "all", rooms, 8, &c_a_tate) && c_a_tate == 1);
    assert(strcmp(rooms[0].engine, "mame2003_plus") == 0 && strcmp(rooms[0].orientation, "tate") == 0);

    assert(online_client_join_room(&guest, tate_host_rm.code, true, esp_sha, &tate_guest_rm, &mm));
    assert(online_client_set_ready(&host, tate_host_rm.id, true, &tate_host_rm));
    assert(online_client_set_ready(&guest, tate_host_rm.id, true, &tate_guest_rm));
    assert(tate_guest_rm.has_launch && tate_guest_rm.launch.input_bytes == 2);
    assert(strcmp(tate_guest_rm.launch.orientation, "tate") == 0);

    command_t cmd_tate;
    assert(online_build_netplay_command(&cmd_tate, tate_mame_path, &tate_guest_rm.launch, ip));
    assert(strcmp(cmd_tate.bytes, "sd:/apps/retroarch-arcade-tate/mame2003_plus_libretro_wii.dol") == 0);
    assert(online_write_handoff_cfg(ONLINE_HANDOFF_FILE, tate_mame_path, &tate_guest_rm.launch, ip));
    assert(online_client_leave(&host, tate_host_rm.id));
    (void)ddp_sha;
    printf("[14/15] TATE Vertical (MAME2003+) room + ZIP SHA-256 + orientation=tate + TATE DOL handoff ok\n");

    /* 15. Scanline Lounge v1: GET /v1/lounge, POST /v1/lounge/heartbeat, POST /v1/chat (/me, chat, since dedup) */
    {
        lounge_poll_resp_t *lp = calloc(1, sizeof *lp);
        assert(lp != NULL);
        lounge_poll_req_t lreq = {
            .channel = "lobby", .since = 0, .nick = prof_host.tag,
            .status = "lobby", .game = "", .room_id = "", .region = "US-E",
            .client_id = prof_host.player_id
        };
        assert(online_client_lounge_poll(&host, &lreq, lp) && lp->ok);
        assert(lp->online_count >= 1);
        uint32_t since_id = lp->next_id;

        int hb_cnt = 0;
        assert(online_client_lounge_heartbeat(&guest, prof_guest.tag, "lobby", "", "", "US-E",
                                              prof_guest.player_id, &hb_cnt));
        assert(hb_cnt >= 2);

        lounge_msg_t sent_msg;
        uint32_t next_id = 0;
        assert(online_client_lounge_chat(&host, "lobby", prof_host.tag, "chat",
                                         "Loopback Lounge hello!", "", prof_host.player_id,
                                         &sent_msg, &next_id, NULL, 0));
        assert(sent_msg.id > since_id && strcmp(sent_msg.text, "Loopback Lounge hello!") == 0);

        lreq.since = since_id;
        assert(online_client_lounge_poll(&guest, &lreq, lp) && lp->ok);
        bool found_msg = false;
        for (int i = 0; i < lp->message_count; i++) {
            if (lp->messages[i].id == sent_msg.id &&
                strcmp(lp->messages[i].text, "Loopback Lounge hello!") == 0) {
                found_msg = true;
            }
        }
        assert(found_msg);
        free(lp);
        printf("[15/15] Scanline Lounge v1 poll/heartbeat/chat/cursor round-trip ok\n");
    }

    online_client_net_down(&host);
    online_client_net_down(&guest);
    puts("LIVE NES + SNES + GENESIS + ARCADE + TATE + LOUNGE LOOPBACK INTEGRATION PASSED");
    return 0;
}
