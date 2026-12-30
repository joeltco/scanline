import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import test from "node:test";
import { generateEd25519KeyPair, signChallenge } from "../src/crypto.mjs";
import { MAX_PATCH_BYTES, crc32, sha256Hex, validatePatchBuffer } from "../src/patch_validate.mjs";
import { createScanlineServer } from "../src/server.mjs";

function encodeBpsVarInt(val) {
  const out = [];
  let n = val;
  for (;;) {
    const x = n & 0x7f;
    n = Math.floor(n / 128);
    if (n === 0) {
      out.push(x | 0x80);
      break;
    }
    out.push(x);
    n -= 1;
  }
  return Buffer.from(out);
}

function buildSyntheticIps(records, truncateSize = null) {
  const parts = [Buffer.from("PATCH", "ascii")];
  for (const r of records) {
    const off = Buffer.from([(r.offset >> 16) & 0xff, (r.offset >> 8) & 0xff, r.offset & 0xff]);
    parts.push(off);
    if (r.rle !== undefined) {
      parts.push(Buffer.from([0, 0, (r.len >> 8) & 0xff, r.len & 0xff, r.rle & 0xff]));
    } else {
      const data = Buffer.from(r.data);
      parts.push(Buffer.from([(data.length >> 8) & 0xff, data.length & 0xff]), data);
    }
  }
  parts.push(Buffer.from("EOF", "ascii"));
  if (truncateSize !== null) {
    parts.push(Buffer.from([(truncateSize >> 16) & 0xff, (truncateSize >> 8) & 0xff, truncateSize & 0xff]));
  }
  return Buffer.concat(parts);
}

function applySyntheticIps(base, records, truncateSize = null) {
  let out = Buffer.from(base);
  for (const r of records) {
    const end = r.offset + (r.rle !== undefined ? r.len : r.data.length);
    if (end > out.length) {
      const grown = Buffer.alloc(end, 0);
      out.copy(grown);
      out = grown;
    }
    if (r.rle !== undefined) {
      out.fill(r.rle & 0xff, r.offset, end);
    } else {
      Buffer.from(r.data).copy(out, r.offset);
    }
  }
  if (truncateSize !== null && truncateSize < out.length) {
    out = out.subarray(0, truncateSize);
  }
  return out;
}

function buildSyntheticBps(base, target) {
  // Use SourceRead for matching prefix, TargetRead for changed bytes, SourceCopy for tail
  const parts = [
    Buffer.from("BPS1", "ascii"),
    encodeBpsVarInt(base.length),
    encodeBpsVarInt(target.length),
    encodeBpsVarInt(0), // metadataSize = 0
  ];
  // Simple valid BPS: TargetRead entire target if small, or mix SourceRead + TargetRead
  const prefix = Math.min(16, base.length, target.length);
  if (prefix > 0 && base.subarray(0, prefix).equals(target.subarray(0, prefix))) {
    // SourceRead (cmd=0)
    parts.push(encodeBpsVarInt(((prefix - 1) << 2) | 0));
    const rem = target.subarray(prefix);
    if (rem.length > 0) {
      // TargetRead (cmd=1)
      parts.push(encodeBpsVarInt(((rem.length - 1) << 2) | 1), rem);
    }
  } else {
    parts.push(encodeBpsVarInt(((target.length - 1) << 2) | 1), target);
  }
  const srcCrc = Buffer.alloc(4);
  srcCrc.writeUInt32LE(crc32(base), 0);
  const dstCrc = Buffer.alloc(4);
  dstCrc.writeUInt32LE(crc32(target), 0);
  const body = Buffer.concat([...parts, srcCrc, dstCrc]);
  const patchCrc = Buffer.alloc(4);
  patchCrc.writeUInt32LE(crc32(body), 0);
  return Buffer.concat([body, patchCrc]);
}

class Client {
  constructor(baseUrl) {
    this.baseUrl = baseUrl;
    const kp = generateEd25519KeyPair();
    this.privateKey = kp.privateKey;
    this.pubkey = kp.pubkeyHex;
    this.token = null;
  }

  async req(method, p, body = null) {
    const headers = {};
    if (this.token) headers.Authorization = `Bearer ${this.token}`;
    let payload;
    if (body !== null) {
      headers["Content-Type"] = "application/json";
      payload = JSON.stringify(body);
    }
    const res = await fetch(`${this.baseUrl}${p}`, { method, headers, body: payload });
    assert.ok(res.headers.get("content-length"), `Missing Content-Length on ${method} ${p}`);
    assert.equal(res.headers.get("transfer-encoding"), null);
    const json = await res.json();
    return { status: res.status, json, headers: res.headers };
  }

  async auth(tag) {
    const ch = await this.req("POST", "/v1/auth/challenge", { pubkey: this.pubkey });
    const sig = signChallenge(this.privateKey, ch.json.challenge);
    const ver = await this.req("POST", "/v1/auth/verify", {
      pubkey: this.pubkey,
      challenge: ch.json.challenge,
      signature: sig,
    });
    assert.equal(ver.status, 200);
    this.token = ver.json.access_token;
    await this.req("PUT", "/v1/profile", { tag, color: "gold", icon: "crt", region: "US-E" });
  }
}

test("Patch validator: accepts valid synthetic IPS/BPS and rejects ROMs, bad CRC32, truncated, oversized", () => {
  const baseRom = Buffer.concat([Buffer.from("NES\x1a\x01\x01\x01\x00"), Buffer.alloc(248, 0x22)]);
  const ips = buildSyntheticIps([
    { offset: 16, data: [0xaa, 0xbb, 0xcc, 0xdd] },
    { offset: 40, rle: 0x55, len: 12 },
  ]);
  const vIps = validatePatchBuffer(ips);
  assert.equal(vIps.ok, true);
  assert.equal(vIps.format, "ips");
  assert.equal(vIps.recordCount, 2);

  const targetRom = Buffer.from(baseRom);
  targetRom[20] = 0x99;
  targetRom[21] = 0x88;
  const bps = buildSyntheticBps(baseRom, targetRom);
  const vBps = validatePatchBuffer(bps);
  assert.equal(vBps.ok, true);
  assert.equal(vBps.format, "bps");
  assert.equal(vBps.sourceCrc32, crc32(baseRom));
  assert.equal(vBps.targetCrc32, crc32(targetRom));

  // Reject NES ROM disguised as patch
  assert.equal(validatePatchBuffer(baseRom).ok, false);
  // Reject corrupted BPS CRC32
  const badBps = Buffer.from(bps);
  badBps[badBps.length - 1] ^= 0xff;
  assert.equal(validatePatchBuffer(badBps).ok, false);
  // Reject truncated IPS missing EOF
  assert.equal(validatePatchBuffer(ips.subarray(0, ips.length - 2)).ok, false);
  // Reject oversized > 256 KB
  const bigIps = Buffer.concat([
    Buffer.from("PATCH", "ascii"),
    Buffer.alloc(MAX_PATCH_BYTES + 16, 0),
    Buffer.from("EOF", "ascii"),
  ]);
  const vBig = validatePatchBuffer(bigIps);
  assert.equal(vBig.ok, false);
  assert.equal(vBig.error, "patch_too_large");
});

test("Stage 5 Modded rooms: ALL/CLASSIC/MODDED filtering, base ROM verification, ephemeral <=256KB Host->Guest patch relay & zero disk persistence", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "scanline-mod-test-"));
  const dbPath = path.join(tmpDir, "test.db");

  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath,
    cleanupIntervalMs: 60_000,
  });

  try {
    const addr = await server.start();
    const host = new Client(addr.httpUrl);
    const guest = new Client(addr.httpUrl);
    const outsider = new Client(addr.httpUrl);
    const classicHost = new Client(addr.httpUrl);

    await host.auth("JOEL");
    await guest.auth("CRT_KID");
    await outsider.auth("STRANGER");
    await classicHost.auth("RETRO84");

    // Synthetic clean base NES ROM + synthetic IPS patch
    const baseRom = Buffer.concat([Buffer.from("NES\x1a\x01\x01\x01\x00"), Buffer.alloc(248, 0x33)]);
    const wrongRom = Buffer.concat([Buffer.from("NES\x1a\x01\x01\x01\x00"), Buffer.alloc(248, 0x77)]);
    const baseSha = sha256Hex(baseRom);
    const wrongSha = sha256Hex(wrongRom);

    const ipsRecs = [
      { offset: 16, data: [0xde, 0xad, 0xbe, 0xef] },
      { offset: 64, rle: 0x42, len: 16 },
    ];
    const ipsBuf = buildSyntheticIps(ipsRecs);
    const patchedRom = applySyntheticIps(baseRom, ipsRecs);
    const patchSha = sha256Hex(ipsBuf);
    const patchedSha = sha256Hex(patchedRom);

    // 1. Create one Classic room + one Modded room
    const classicRes = await classicHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Classic Game",
      rom_sha256: baseSha,
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(classicRes.status, 201);
    assert.equal(classicRes.json.room.is_modded, false);
    assert.equal(classicRes.json.room.patch, null);

    // Reject oversized patch metadata (> 256 KB)
    const oversizedMeta = await host.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Too Big Mod",
      rom_sha256: patchedSha,
      base_rom_sha256: baseSha,
      is_modded: true,
      patch: {
        name: "SYNTH_BIG.IPS",
        format: "ips",
        size: MAX_PATCH_BYTES + 1,
        sha256: patchSha,
      },
    });
    assert.equal(oversizedMeta.status, 413);
    assert.equal(oversizedMeta.json.error, "patch_too_large");

    // Reject path traversal in patch.name
    const badName = await host.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Bad Name Mod",
      rom_sha256: patchedSha,
      base_rom_sha256: baseSha,
      is_modded: true,
      patch: { name: "../evil.ips", format: "ips", size: ipsBuf.length, sha256: patchSha },
    });
    assert.equal(badName.status, 400);
    assert.equal(badName.json.error, "invalid_patch_name");

    const modRes = await host.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Synth Co-op Test",
      rom_sha256: patchedSha,
      base_rom_sha256: baseSha,
      is_modded: true,
      patch: {
        name: "SYNTH_COOP.IPS",
        format: "ips",
        size: ipsBuf.length,
        sha256: patchSha,
      },
      region: "US-E",
      video_timing: "ntsc",
      mode: "rollback",
      delay: 2,
    });
    assert.equal(modRes.status, 201);
    const modRoom = modRes.json.room;
    assert.equal(modRoom.is_modded, true);
    assert.equal(modRoom.base_rom_sha256, baseSha);
    assert.equal(modRoom.rom_sha256, patchedSha);
    assert.equal(modRoom.patch.available, false);

    // 2. Host patch upload rejects non-patch (NES ROM) and oversized payload (>256KB)
    const uploadRom = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      method: "PUT",
      headers: {
        Authorization: `Bearer ${host.token}`,
        "Content-Type": "application/octet-stream",
      },
      body: baseRom,
    });
    assert.equal(uploadRom.status, 400);
    assert.equal((await uploadRom.json()).error, "invalid_patch");

    const uploadHuge = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      method: "PUT",
      headers: {
        Authorization: `Bearer ${host.token}`,
        "Content-Type": "application/octet-stream",
      },
      body: Buffer.alloc(MAX_PATCH_BYTES + 1024, 0x41),
    });
    assert.equal(uploadHuge.status, 413);
    assert.equal((await uploadHuge.json()).error, "patch_too_large");

    // Valid host upload succeeds and stages patch ephemerally in RAM only
    const uploadOk = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      method: "PUT",
      headers: {
        Authorization: `Bearer ${host.token}`,
        "Content-Type": "application/octet-stream",
      },
      body: ipsBuf,
    });
    assert.equal(uploadOk.status, 200);
    const uploadJson = await uploadOk.json();
    assert.equal(uploadJson.room.patch.available, true);

    // 3. Lobby ALL / CLASSIC / MODDED filter tests
    const listAll = await guest.req("GET", "/v1/rooms?system=nes&filter=all");
    assert.equal(listAll.json.rooms.length, 2);
    const listClassic = await guest.req("GET", "/v1/rooms?system=nes&filter=classic");
    assert.equal(listClassic.json.rooms.length, 1);
    assert.equal(listClassic.json.rooms[0].is_modded, false);
    const listModded = await guest.req("GET", "/v1/rooms?system=nes&filter=modded");
    assert.equal(listModded.json.rooms.length, 1);
    assert.equal(listModded.json.rooms[0].is_modded, true);
    assert.equal(listModded.json.rooms[0].patch.name, "SYNTH_COOP.IPS");
    assert.equal(listModded.json.rooms[0].patch.available, true);

    // 4. Outsider cannot download patch without joining with matching base ROM
    const outDl = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      headers: { Authorization: `Bearer ${outsider.token}` },
    });
    assert.equal(outDl.status, 403);

    // 5. Guest with wrong base ROM is rejected with 409 rom_mismatch
    const badJoin = await guest.req("POST", "/v1/rooms/join", {
      room_id: modRoom.id,
      base_rom_sha256: wrongSha,
    });
    assert.equal(badJoin.status, 409);
    assert.equal(badJoin.json.error, "rom_mismatch");
    assert.equal(badJoin.json.expected_base_rom_sha256, baseSha);

    // 6. Guest with matching clean base ROM joins Waiting Room (patch_synced=false)
    const joinOk = await guest.req("POST", "/v1/rooms/join", {
      room_id: modRoom.id,
      base_rom_sha256: baseSha,
    });
    assert.equal(joinOk.status, 200);
    const p2Slot = joinOk.json.room.players.find((p) => p.slot === 1);
    assert.equal(p2Slot.base_rom_verified, true);
    assert.equal(p2Slot.patch_synced, false);

    // Guest CANNOT ready up before downloading & verifying patch
    const prematureReady = await guest.req("POST", `/v1/rooms/${modRoom.id}/ready`, { ready: true });
    assert.equal(prematureReady.status, 409);
    assert.equal(prematureReady.json.error, "patch_required");

    // 7. Guest opts in to Download Patch from Host -> verifies SHA-256 -> applies in memory -> confirms!
    const dlRes = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    assert.equal(dlRes.status, 200);
    assert.equal(dlRes.headers.get("content-length"), String(ipsBuf.length));
    assert.equal(dlRes.headers.get("transfer-encoding"), null);
    const dlBuf = Buffer.from(await dlRes.arrayBuffer());
    assert.equal(sha256Hex(dlBuf), patchSha);
    assert.deepEqual(dlBuf, ipsBuf);

    // Wrong patched SHA rejected on confirm
    const badConfirm = await guest.req("POST", `/v1/rooms/${modRoom.id}/patch/confirm`, {
      rom_sha256: wrongSha,
    });
    assert.equal(badConfirm.status, 409);

    // Correct patched SHA accepted AND immediately purges ephemeral patch from server RAM!
    const okConfirm = await guest.req("POST", `/v1/rooms/${modRoom.id}/patch/confirm`, {
      rom_sha256: patchedSha,
    });
    assert.equal(okConfirm.status, 200);
    assert.equal(okConfirm.json.room.patch.available, false);
    assert.equal(okConfirm.json.room.players.find((p) => p.slot === 1).patch_synced, true);

    // Patch is now purged from RAM (404 on subsequent download)
    const afterPurge = await fetch(`${addr.httpUrl}/v1/rooms/${modRoom.id}/patch`, {
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    assert.equal(afterPurge.status, 404);

    // 8. Both ready -> UDP launch tokens issued with patched rom_sha256!
    await host.req("POST", `/v1/rooms/${modRoom.id}/ready`, { ready: true });
    const gReady = await guest.req("POST", `/v1/rooms/${modRoom.id}/ready`, { ready: true });
    assert.equal(gReady.status, 200);
    assert.equal(gReady.json.room.state, "launching");
    assert.equal(gReady.json.room.launch.rom_sha256, patchedSha);
    assert.equal(gReady.json.room.launch.base_rom_sha256, baseSha);
    assert.equal(gReady.json.room.launch.is_modded, true);

    // 9. Verify zero patch files or patch bytes were ever persisted to disk
    const diskFiles = fs.readdirSync(tmpDir);
    assert.ok(diskFiles.every((f) => !f.endsWith(".ips") && !f.endsWith(".bps")));
    const dbBytes = fs.readFileSync(dbPath);
    assert.equal(dbBytes.includes(Buffer.from("SYNTH_COOP.IPS")), false);
  } finally {
    await server.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("SNES Modded room: BPS ephemeral Host->Guest patch relay with SNES9XGX launch block", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "scanline-snes-mod-"));
  const dbPath = path.join(tmpDir, "test.db");

  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath,
    cleanupIntervalMs: 60_000,
  });

  try {
    const addr = await server.start();
    const host = new Client(addr.httpUrl);
    const guest = new Client(addr.httpUrl);
    await host.auth("SNES_HOST");
    await guest.auth("SNES_GUEST");

    // Synthetic headerless SNES ROM (8192 bytes) + BPS patch
    const baseSnes = Buffer.alloc(8192, 0x42);
    const patchedSnes = Buffer.from(baseSnes);
    patchedSnes[64] = 0xde;
    patchedSnes[65] = 0xad;
    const bpsBuf = buildSyntheticBps(baseSnes, patchedSnes);
    const baseSha = sha256Hex(baseSnes);
    const patchSha = sha256Hex(bpsBuf);
    const patchedSha = sha256Hex(patchedSnes);

    const created = await host.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "snes",
      engine: "snes9xgx",
      title: "Super Mario World Mod",
      rom_sha256: patchedSha,
      base_rom_sha256: baseSha,
      is_modded: true,
      patch: {
        name: "SNES_COOP_TEST.BPS",
        format: "bps",
        size: bpsBuf.length,
        sha256: patchSha,
      },
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(created.status, 201);
    const room = created.json.room;
    assert.equal(room.system, "snes");
    assert.equal(room.engine, "snes9xgx");
    assert.equal(room.input_bytes, 2);

    const up = await fetch(`${addr.httpUrl}/v1/rooms/${room.id}/patch`, {
      method: "PUT",
      headers: { Authorization: `Bearer ${host.token}`, "Content-Type": "application/octet-stream" },
      body: bpsBuf,
    });
    assert.equal(up.status, 200);

    const listSnesMod = await guest.req("GET", "/v1/rooms?system=snes&filter=modded");
    assert.equal(listSnesMod.json.rooms.length, 1);
    assert.equal(listSnesMod.json.rooms[0].system, "snes");
    assert.equal(listSnesMod.json.rooms[0].patch.format, "bps");

    const joined = await guest.req("POST", "/v1/rooms/join", {
      room_id: room.id,
      base_rom_sha256: baseSha,
    });
    assert.equal(joined.status, 200);

    const dl = await fetch(`${addr.httpUrl}/v1/rooms/${room.id}/patch`, {
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    assert.equal(dl.status, 200);
    assert.deepEqual(Buffer.from(await dl.arrayBuffer()), bpsBuf);

    const conf = await guest.req("POST", `/v1/rooms/${room.id}/patch/confirm`, {
      rom_sha256: patchedSha,
    });
    assert.equal(conf.status, 200);
    assert.equal(conf.json.room.patch.available, false);

    await host.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const gReady = await guest.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    assert.equal(gReady.json.room.launch.system, "snes");
    assert.equal(gReady.json.room.launch.engine, "snes9xgx");
    assert.equal(gReady.json.room.launch.input_bytes, 2);
    assert.equal(gReady.json.room.launch.is_modded, true);
  } finally {
    await server.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Genesis Modded room: BPS ephemeral Host->Guest patch relay with GenPlusGX launch block & zero disk persistence", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "scanline-gen-mod-"));
  const dbPath = path.join(tmpDir, "test.db");

  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath,
    cleanupIntervalMs: 60_000,
  });

  try {
    const addr = await server.start();
    const host = new Client(addr.httpUrl);
    const guest = new Client(addr.httpUrl);
    await host.auth("GEN_HOST");
    await guest.auth("GEN_GUEST");

    // Synthetic canonical Genesis ROM (16384 bytes) + BPS patch
    const baseGen = Buffer.alloc(16384, 0x33);
    Buffer.from("SEGA GENESIS    ").copy(baseGen, 0x100);
    const patchedGen = Buffer.from(baseGen);
    patchedGen[0x200] = 0x5e;
    patchedGen[0x201] = 0x6a;
    const bpsBuf = buildSyntheticBps(baseGen, patchedGen);
    const baseSha = sha256Hex(baseGen);
    const patchSha = sha256Hex(bpsBuf);
    const patchedSha = sha256Hex(patchedGen);

    const created = await host.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "genesis",
      engine: "genplus-gx",
      title: "Sonic 2 Mod",
      rom_sha256: patchedSha,
      base_rom_sha256: baseSha,
      is_modded: true,
      patch: {
        name: "GEN_COOP_TEST.BPS",
        format: "bps",
        size: bpsBuf.length,
        sha256: patchSha,
      },
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(created.status, 201);
    const room = created.json.room;
    assert.equal(room.system, "genesis");
    assert.equal(room.engine, "genplus-gx");
    assert.equal(room.input_bytes, 2);

    const up = await fetch(`${addr.httpUrl}/v1/rooms/${room.id}/patch`, {
      method: "PUT",
      headers: { Authorization: `Bearer ${host.token}`, "Content-Type": "application/octet-stream" },
      body: bpsBuf,
    });
    assert.equal(up.status, 200);

    const listGenMod = await guest.req("GET", "/v1/rooms?system=genesis&filter=modded");
    assert.equal(listGenMod.json.rooms.length, 1);
    assert.equal(listGenMod.json.rooms[0].system, "genesis");
    assert.equal(listGenMod.json.rooms[0].engine, "genplus-gx");
    assert.equal(listGenMod.json.rooms[0].patch.format, "bps");

    const joined = await guest.req("POST", "/v1/rooms/join", {
      room_id: room.id,
      base_rom_sha256: baseSha,
    });
    assert.equal(joined.status, 200);

    const dl = await fetch(`${addr.httpUrl}/v1/rooms/${room.id}/patch`, {
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    assert.equal(dl.status, 200);
    assert.deepEqual(Buffer.from(await dl.arrayBuffer()), bpsBuf);

    const conf = await guest.req("POST", `/v1/rooms/${room.id}/patch/confirm`, {
      rom_sha256: patchedSha,
    });
    assert.equal(conf.status, 200);
    assert.equal(conf.json.room.patch.available, false);

    // Ephemeral RAM buffer purged immediately after confirm
    const afterPurge = await fetch(`${addr.httpUrl}/v1/rooms/${room.id}/patch`, {
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    assert.equal(afterPurge.status, 404);

    await host.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const gReady = await guest.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    assert.equal(gReady.json.room.launch.system, "genesis");
    assert.equal(gReady.json.room.launch.engine, "genplus-gx");
    assert.equal(gReady.json.room.launch.input_bytes, 2);
    assert.equal(gReady.json.room.launch.is_modded, true);

    const diskFiles = fs.readdirSync(tmpDir);
    assert.ok(diskFiles.every((f) => !f.endsWith(".ips") && !f.endsWith(".bps")));
    const dbBytes = fs.readFileSync(dbPath);
    assert.equal(dbBytes.includes(Buffer.from("GEN_COOP_TEST.BPS")), false);
  } finally {
    await server.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
