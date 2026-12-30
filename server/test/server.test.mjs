import assert from "node:assert/strict";
import crypto from "node:crypto";
import dgram from "node:dgram";
import test from "node:test";
import { generateEd25519KeyPair, signChallenge, verifyUdpAuthTag } from "../src/crypto.mjs";
import { createScanlineServer } from "../src/server.mjs";
import {
  ARCADE_PAD_BITS,
  CMD_FLAGS,
  GENESIS_PAD_BITS,
  PKT_ARCADE_INPUT_LEN,
  PKT_GENESIS_INPUT_LEN,
  PKT_SNES_INPUT_LEN,
  PKT_TYPE,
  SLOT_P1,
  SLOT_P2,
  SLOT_SERVER,
  decodeArcadeInputs,
  decodeGenesisInputs,
  decodePacket,
  decodeSnesInputs,
  encodeArcadeInputs,
  encodeGenesisInputs,
  encodePacket,
  encodeSnesInputs,
} from "../src/udp_relay.mjs";

const CONTRA_SHA256 = crypto.createHash("sha256").update("contra-usa-nes-fixture").digest("hex");
const SMB3_SHA256 = crypto.createHash("sha256").update("smb3-usa-nes-fixture").digest("hex");

class SimulatedWiiClient {
  constructor(baseUrl) {
    this.baseUrl = baseUrl;
    const kp = generateEd25519KeyPair();
    this.privateKey = kp.privateKey;
    this.pubkey = kp.pubkeyHex;
    this.token = null;
    this.profile = null;
  }

  async req(method, path, body = null, extraHeaders = {}) {
    const headers = { ...extraHeaders };
    if (this.token) {
      headers.Authorization = `Bearer ${this.token}`;
    }
    let payload;
    if (body !== null) {
      headers["Content-Type"] = "application/json";
      payload = JSON.stringify(body);
    }
    const res = await fetch(`${this.baseUrl}${path}`, {
      method,
      headers,
      body: payload,
    });
    // Verify BearSSL Wii compatibility: explicit Content-Length, no chunked transfer encoding.
    assert.ok(res.headers.get("content-length"), `Missing Content-Length on ${method} ${path}`);
    assert.equal(res.headers.get("transfer-encoding"), null);
    const json = await res.json();
    return { status: res.status, json, headers: res.headers };
  }

  async authenticate() {
    const ch = await this.req("POST", "/v1/auth/challenge", { pubkey: this.pubkey });
    assert.equal(ch.status, 200);
    const signature = signChallenge(this.privateKey, ch.json.challenge);
    const ver = await this.req("POST", "/v1/auth/verify", {
      pubkey: this.pubkey,
      challenge: ch.json.challenge,
      signature,
    });
    assert.equal(ver.status, 200);
    this.token = ver.json.access_token;
    this.profile = ver.json.profile;
    return { challenge: ch.json.challenge, signature, verifyRes: ver.json };
  }

  async setProfile(fields) {
    const res = await this.req("PUT", "/v1/profile", fields);
    if (res.status === 200) this.profile = res.json.profile;
    return res;
  }
}

class SimulatedUdpPeer {
  constructor(launch) {
    this.launch = launch;
    this.tokenBuf = Buffer.from(launch.udp_token, "hex");
    this.socket = dgram.createSocket("udp4");
    this.queue = [];
    this.waiters = [];

    this.socket.on("message", (msg) => {
      const validAuth = verifyUdpAuthTag(this.tokenBuf, msg);
      const pkt = decodePacket(msg);
      const item = { raw: msg, pkt, validAuth, receivedAt: performance.now() };
      if (this.waiters.length > 0) {
        const resolve = this.waiters.shift();
        resolve(item);
      } else {
        this.queue.push(item);
      }
    });
  }

  async bind() {
    await new Promise((resolve) => this.socket.bind(0, "127.0.0.1", resolve));
  }

  send({ type, frame = 0, ackFrame = 0, count = 0, cmd = 0, payload = null, customTokenBuf = null }) {
    const buf = encodePacket({
      type,
      slot: this.launch.slot,
      sessionId: this.launch.session_id,
      frame,
      ackFrame,
      count,
      cmd,
      payload,
      tokenBuf: customTokenBuf ?? this.tokenBuf,
    });
    return new Promise((resolve, reject) => {
      this.socket.send(buf, this.launch.relay_udp_port, this.launch.relay_host, (err) => {
        if (err) reject(err);
        else resolve(buf);
      });
    });
  }

  recv(timeoutMs = 1500) {
    if (this.queue.length > 0) {
      return Promise.resolve(this.queue.shift());
    }
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        const idx = this.waiters.indexOf(onMsg);
        if (idx >= 0) this.waiters.splice(idx, 1);
        reject(new Error(`UDP recv timeout after ${timeoutMs}ms`));
      }, timeoutMs);
      const onMsg = (item) => {
        clearTimeout(timer);
        resolve(item);
      };
      this.waiters.push(onMsg);
    });
  }

  async close() {
    await new Promise((resolve) => {
      try {
        this.socket.close(() => resolve());
      } catch {
        resolve();
      }
    });
  }
}

test("End-to-end Scanline Online flow: Ed25519 auth, tags, rooms, ROM SHA-256, ready->launch, real UDP relay + RTT, friends/block/kick/profanity", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    adminKey: "test-admin-secret",
    cleanupIntervalMs: 60_000,
  });

  const peersToClose = [];
  try {
    const addr = await server.start();

    // Health check
    const healthRes = await fetch(`${addr.httpUrl}/v1/health`);
    assert.equal(healthRes.status, 200);
    const health = await healthRes.json();
    assert.equal(health.ok, true);
    assert.equal(health.relay_udp_port, addr.udpPort);

    // 1. Device Ed25519 Auth + Replay & Bad-Signature Protection
    const joel = new SimulatedWiiClient(addr.httpUrl);
    const crtKid = new SimulatedWiiClient(addr.httpUrl);
    const stranger = new SimulatedWiiClient(addr.httpUrl);

    const joelAuth = await joel.authenticate();
    assert.equal(joelAuth.verifyRes.created, true);
    assert.equal(joel.profile.profile_set, false);

    // Replaying the exact same challenge must fail (single-use nonce).
    const replay = await joel.req("POST", "/v1/auth/verify", {
      pubkey: joel.pubkey,
      challenge: joelAuth.challenge,
      signature: joelAuth.signature,
    });
    assert.equal(replay.status, 401);
    assert.equal(replay.json.error, "invalid_challenge");

    // Wrong signature must fail.
    const ch2 = await crtKid.req("POST", "/v1/auth/challenge", { pubkey: crtKid.pubkey });
    const badSig = signChallenge(joel.privateKey, ch2.json.challenge); // signed with wrong key!
    const badVer = await crtKid.req("POST", "/v1/auth/verify", {
      pubkey: crtKid.pubkey,
      challenge: ch2.json.challenge,
      signature: badSig,
    });
    assert.equal(badVer.status, 401);
    assert.equal(badVer.json.error, "invalid_signature");

    await crtKid.authenticate();
    await stranger.authenticate();

    // 2. Gamer Tag validation, profanity filter, auto #NNNN discriminator
    const profRes = await joel.setProfile({ tag: "F_U_C_K" });
    assert.equal(profRes.status, 400);
    assert.equal(profRes.json.error, "profanity_rejected");

    const badRegion = await joel.setProfile({ tag: "JOEL", region: "MARS" });
    assert.equal(badRegion.status, 400);
    assert.equal(badRegion.json.error, "invalid_region");

    const p1Res = await joel.setProfile({ tag: "joel", color: "gold", icon: "crt", region: "US-E" });
    assert.equal(p1Res.status, 200);
    assert.equal(joel.profile.tag, "JOEL");
    assert.match(joel.profile.discriminator, /^\d{4}$/);
    assert.equal(joel.profile.handle, `JOEL#${joel.profile.discriminator}`);

    // Duplicate tag gets distinct #NNNN discriminator automatically.
    await stranger.setProfile({ tag: "JOEL", color: "red", icon: "star", region: "EU" });
    assert.equal(stranger.profile.tag, "JOEL");
    assert.notEqual(stranger.profile.discriminator, joel.profile.discriminator);

    await crtKid.setProfile({ tag: "CRT_KID", color: "cyan", icon: "pad", region: "US-E" });
    assert.equal(crtKid.profile.tag, "CRT_KID");

    // 3. Friends list & online status
    const addFr = await joel.req("POST", "/v1/friends", { handle: crtKid.profile.handle });
    assert.equal(addFr.status, 201);
    const frList = await joel.req("GET", "/v1/friends");
    assert.equal(frList.status, 200);
    assert.equal(frList.json.friends.length, 1);
    assert.equal(frList.json.friends[0].handle, crtKid.profile.handle);
    assert.equal(frList.json.friends[0].status, "online");

    // 4. Reject unwired emulators & oversized payloads (no ROMs ever touch server)
    const unwired = await joel.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "some_other_emu",
      title: "Contra",
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(unwired.status, 400);
    assert.equal(unwired.json.error, "unsupported_engine");

    const hugePayload = await joel.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Contra",
      rom_sha256: CONTRA_SHA256,
      fake_rom: "A".repeat(8192),
    });
    assert.equal(hugePayload.status, 413);
    assert.equal(hugePayload.json.error, "payload_too_large");

    // 5. Public room creation, listing, filtering, ROM SHA-256 mismatch vs match
    const pubRoomRes = await joel.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Contra",
      rom_sha256: CONTRA_SHA256,
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(pubRoomRes.status, 201);
    const pubRoom = pubRoomRes.json.room;
    assert.equal(pubRoom.code.length, 4);
    assert.ok(!/[0O1I]/.test(pubRoom.code));
    assert.equal(pubRoom.system, "nes");
    assert.equal(pubRoom.engine, "fceugx");

    // Friend presence reflects in_lobby + public room code
    const frInLobby = await crtKid.req("POST", "/v1/friends", { handle: joel.profile.handle });
    assert.equal(frInLobby.status, 201);
    const crtFriends = await crtKid.req("GET", "/v1/friends");
    assert.equal(crtFriends.json.friends[0].status, "in_lobby");
    assert.equal(crtFriends.json.friends[0].room_code, pubRoom.code);

    // Public room browser with ROM filter
    const listAll = await crtKid.req("GET", "/v1/rooms?system=nes");
    assert.equal(listAll.status, 200);
    assert.equal(listAll.json.rooms.length, 1);
    assert.equal(listAll.json.rooms[0].id, pubRoom.id);

    const listMatch = await crtKid.req("GET", `/v1/rooms?rom_sha256=${CONTRA_SHA256}`);
    assert.equal(listMatch.json.rooms.length, 1);
    const listOther = await crtKid.req("GET", `/v1/rooms?rom_sha256=${SMB3_SHA256}`);
    assert.equal(listOther.json.rooms.length, 0);

    // ROM SHA-256 mismatch rejected with 409 + expected hash
    const mismatch = await crtKid.req("POST", "/v1/rooms/join", {
      room_id: pubRoom.id,
      rom_sha256: SMB3_SHA256,
    });
    assert.equal(mismatch.status, 409);
    assert.equal(mismatch.json.error, "rom_mismatch");
    assert.equal(mismatch.json.expected_rom_sha256, CONTRA_SHA256);

    // Valid ROM SHA-256 join succeeds
    const joinOk = await crtKid.req("POST", "/v1/rooms/join", {
      room_id: pubRoom.id,
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(joinOk.status, 200);
    assert.equal(joinOk.json.room.players.length, 2);
    assert.equal(joinOk.json.room.players[1].seat, "P2");

    // 6. Host Kick enforcement (non-host denied, host kicks P2, kicked P2 cannot rejoin)
    const guestKick = await crtKid.req("POST", `/v1/rooms/${pubRoom.id}/kick`, {
      player_id: joel.profile.player_id,
    });
    assert.equal(guestKick.status, 403);
    assert.equal(guestKick.json.error, "not_host");

    const hostKick = await joel.req("POST", `/v1/rooms/${pubRoom.id}/kick`, {
      player_id: crtKid.profile.player_id,
    });
    assert.equal(hostKick.status, 200);
    assert.equal(hostKick.json.room.players.length, 1);

    const rejoinKicked = await crtKid.req("POST", "/v1/rooms/join", {
      room_id: pubRoom.id,
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(rejoinKicked.status, 403);
    assert.equal(rejoinKicked.json.error, "kicked");

    // Leave public room (host leaving closes it)
    const leavePub = await joel.req("POST", `/v1/rooms/${pubRoom.id}/leave`);
    assert.equal(leavePub.status, 200);
    assert.equal(leavePub.json.closed, true);

    // 7. Block list enforcement (hidden from browser, blocked from joining, severs friendship)
    const blockRes = await joel.req("POST", "/v1/blocks", { handle: stranger.profile.handle });
    assert.equal(blockRes.status, 201);

    const strangerRoomRes = await stranger.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Super Mario Bros 3",
      rom_sha256: SMB3_SHA256,
    });
    assert.equal(strangerRoomRes.status, 201);
    const strangerRoom = strangerRoomRes.json.room;

    // Joel does NOT see blocked stranger's room in public browser
    const joelBrowse = await joel.req("GET", "/v1/rooms?system=nes");
    assert.equal(joelBrowse.json.rooms.length, 0);

    // Stranger cannot join Joel's room either (bidirectional block)
    const privRoomRes = await joel.req("POST", "/v1/rooms", {
      visibility: "private",
      system: "nes",
      engine: "fceugx",
      title: "Contra Private",
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(privRoomRes.status, 201);
    const privRoom = privRoomRes.json.room;

    // Private room is NOT listed in public browser for anyone (even non-blocked crtKid)
    const crtBrowse = await crtKid.req("GET", "/v1/rooms?system=nes");
    assert.ok(!crtBrowse.json.rooms.some((r) => r.id === privRoom.id));

    const blockedJoin = await stranger.req("POST", "/v1/rooms/join", {
      code: privRoom.code,
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(blockedJoin.status, 403);
    assert.equal(blockedJoin.json.error, "blocked");

    // 8. Private 4-char code join + Ready up -> Launch UDP session
    const privJoin = await crtKid.req("POST", "/v1/rooms/join", {
      code: privRoom.code,
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(privJoin.status, 200);
    assert.equal(privJoin.json.room.players.length, 2);

    const r1 = await joel.req("POST", `/v1/rooms/${privRoom.id}/ready`, { ready: true });
    assert.equal(r1.status, 200);
    assert.equal(r1.json.room.state, "waiting");
    assert.equal(r1.json.room.launch, undefined);

    const r2 = await crtKid.req("POST", `/v1/rooms/${privRoom.id}/ready`, { ready: true });
    assert.equal(r2.status, 200);
    assert.equal(r2.json.room.state, "launching");
    const p2Launch = r2.json.room.launch;
    assert.ok(p2Launch);
    assert.equal(p2Launch.slot, SLOT_P2);
    assert.equal(p2Launch.seat, "P2");
    assert.equal(p2Launch.role, "guest");
    assert.equal(p2Launch.relay_udp_port, addr.udpPort);

    // P1 polls room and receives its own distinct udp_token for the same session_id
    const p1Poll = await joel.req("GET", `/v1/rooms/${privRoom.id}`);
    assert.equal(p1Poll.status, 200);
    const p1Launch = p1Poll.json.room.launch;
    assert.ok(p1Launch);
    assert.equal(p1Launch.slot, SLOT_P1);
    assert.equal(p1Launch.seat, "P1");
    assert.equal(p1Launch.role, "host");
    assert.equal(p1Launch.session_id, p2Launch.session_id);
    assert.notEqual(p1Launch.udp_token, p2Launch.udp_token);

    // 9. Real Low-Latency UDP Packet Relay between P1 & P2
    const peer1 = new SimulatedUdpPeer(p1Launch);
    const peer2 = new SimulatedUdpPeer(p2Launch);
    peersToClose.push(peer1, peer2);
    await peer1.bind();
    await peer2.bind();

    // Spoofed auth_tag packet must be dropped cleanly
    await peer1.send({
      type: PKT_TYPE.HELLO,
      customTokenBuf: crypto.randomBytes(16),
    });

    // P1 sends authentic HELLO -> receives server ack (mask=1: P1 connected)
    await peer1.send({ type: PKT_TYPE.HELLO, frame: 0 });
    const h1 = await peer1.recv();
    assert.equal(h1.validAuth, true);
    assert.equal(h1.pkt.type, PKT_TYPE.HELLO);
    assert.equal(h1.pkt.slot, SLOT_SERVER);
    assert.equal(h1.pkt.cmd, 1);

    // P2 sends authentic HELLO -> BOTH P2 and P1 receive paired notification (mask=3)
    await peer2.send({ type: PKT_TYPE.HELLO, frame: 0 });
    const [h2, h1Paired] = await Promise.all([peer2.recv(), peer1.recv()]);
    assert.equal(h2.validAuth, true);
    assert.equal(h2.pkt.type, PKT_TYPE.HELLO);
    assert.equal(h2.pkt.cmd, 3);
    assert.equal(h1Paired.validAuth, true);
    assert.equal(h1Paired.pkt.type, PKT_TYPE.HELLO);
    assert.equal(h1Paired.pkt.cmd, 3);

    // Room state is now in_game
    const inGameRoom = await joel.req("GET", `/v1/rooms/${privRoom.id}`);
    assert.equal(inGameRoom.json.room.state, "in_game");

    // Relay PING/PONG RTT echo test (cmd=0x00)
    const pingTs = Buffer.alloc(8);
    pingTs.writeBigUInt64BE(BigInt(Math.round(performance.now() * 1000)), 0);
    const t0 = performance.now();
    await peer1.send({ type: PKT_TYPE.PING, frame: 10, cmd: 0, payload: pingTs });
    const relayPong = await peer1.recv();
    const rttMs = performance.now() - t0;
    assert.equal(relayPong.validAuth, true);
    assert.equal(relayPong.pkt.type, PKT_TYPE.PONG);
    assert.equal(relayPong.pkt.slot, SLOT_SERVER);
    assert.equal(relayPong.pkt.frame, 10);
    assert.deepEqual(relayPong.pkt.payload, pingTs);
    assert.ok(rttMs < 100, `Unexpectedly high loopback RTT: ${rttMs}ms`);

    // Peer-to-peer PING/PONG forwarded through relay (cmd=CMD_FLAGS.PING_PEER)
    await peer1.send({ type: PKT_TYPE.PING, frame: 11, cmd: CMD_FLAGS.PING_PEER, payload: pingTs });
    const fwdPing = await peer2.recv();
    assert.equal(fwdPing.validAuth, true);
    assert.equal(fwdPing.pkt.type, PKT_TYPE.PING);
    assert.equal(fwdPing.pkt.slot, SLOT_P1);
    await peer2.send({ type: PKT_TYPE.PONG, frame: 11, cmd: CMD_FLAGS.PING_PEER, payload: fwdPing.pkt.payload });
    const fwdPong = await peer1.recv();
    assert.equal(fwdPong.validAuth, true);
    assert.equal(fwdPong.pkt.type, PKT_TYPE.PONG);
    assert.equal(fwdPong.pkt.slot, SLOT_P2);
    assert.deepEqual(fwdPong.pkt.payload, pingTs);

    // Bidirectional 20-frame INPUT exchange (redundant 8-frame NES joypad window)
    for (let f = 1; f <= 20; f++) {
      const p1Inputs = Buffer.from([f & 0xff, (f - 1) & 0xff, 0, 0, 0, 0, 0, 0]);
      const p2Inputs = Buffer.from([(0x80 | f) & 0xff, 0x40, 0, 0, 0, 0, 0, 0]);
      await peer1.send({ type: PKT_TYPE.INPUT, frame: f, ackFrame: f - 1, count: 2, payload: p1Inputs });
      await peer2.send({ type: PKT_TYPE.INPUT, frame: f, ackFrame: f - 1, count: 2, payload: p2Inputs });
      const [rxAt2, rxAt1] = await Promise.all([peer2.recv(), peer1.recv()]);
      assert.equal(rxAt2.validAuth, true);
      assert.equal(rxAt2.pkt.type, PKT_TYPE.INPUT);
      assert.equal(rxAt2.pkt.slot, SLOT_P1);
      assert.equal(rxAt2.pkt.frame, f);
      assert.deepEqual(rxAt2.pkt.payload, p1Inputs);

      assert.equal(rxAt1.validAuth, true);
      assert.equal(rxAt1.pkt.type, PKT_TYPE.INPUT);
      assert.equal(rxAt1.pkt.slot, SLOT_P2);
      assert.equal(rxAt1.pkt.frame, f);
      assert.deepEqual(rxAt1.pkt.payload, p2Inputs);
    }

    // ROLLBACK_SYNC (60-frame CRC32 / state chunk) & PAUSE packets forwarded intact
    const syncPayload = Buffer.from("FCSX-SYNC-CHUNK-1234567890", "utf8");
    await peer1.send({ type: PKT_TYPE.ROLLBACK_SYNC, frame: 60, count: 1, payload: syncPayload });
    const rxSync = await peer2.recv();
    assert.equal(rxSync.validAuth, true);
    assert.equal(rxSync.pkt.type, PKT_TYPE.ROLLBACK_SYNC);
    assert.deepEqual(rxSync.pkt.payload, syncPayload);

    await peer2.send({ type: PKT_TYPE.PAUSE, frame: 61, cmd: CMD_FLAGS.PAUSE });
    const rxPause = await peer1.recv();
    assert.equal(rxPause.validAuth, true);
    assert.equal(rxPause.pkt.type, PKT_TYPE.PAUSE);
    assert.equal(rxPause.pkt.cmd, CMD_FLAGS.PAUSE);

    // Clean BYE forwarded to peer & automatically cleans up session + room
    await peer1.send({ type: PKT_TYPE.BYE, frame: 62, cmd: CMD_FLAGS.LEAVE });
    const rxBye = await peer2.recv();
    assert.equal(rxBye.validAuth, true);
    assert.equal(rxBye.pkt.type, PKT_TYPE.BYE);

    assert.equal(server.relay.getStats().active_sessions, 0);
    assert.equal(server.relay.getStats().droppedAuthFailed, 1);
    const closedCheck = await joel.req("GET", `/v1/rooms/${privRoom.id}`);
    assert.equal(closedCheck.status, 404);

    // 10. Admin Banlist enforcement (pubkey ban revokes token + closes active room)
    const banRes = await fetch(`${addr.httpUrl}/v1/admin/ban`, {
      method: "POST",
      headers: { "Content-Type": "application/json", "X-Admin-Key": "test-admin-secret" },
      body: JSON.stringify({ pubkey: stranger.pubkey, reason: "griefing" }),
    });
    assert.equal(banRes.status, 201);

    // Stranger's active room was closed automatically & existing token rejected
    const strangerAfterBan = await stranger.req("GET", "/v1/profile");
    assert.equal(strangerAfterBan.status, 401); // token revoked on ban
    const strangerReauth = await stranger.req("POST", "/v1/auth/challenge", { pubkey: stranger.pubkey });
    assert.equal(strangerReauth.status, 403);
    assert.equal(strangerReauth.json.error, "banned");
    const strangerRoomGone = await crtKid.req("GET", `/v1/rooms/${strangerRoom.id}`);
    assert.equal(strangerRoomGone.status, 404);
  } finally {
    for (const p of peersToClose) await p.close();
    await server.close();
  }
});

test("HTTP rate limiting, UDP idle expiry, and clean room cleanup on timeout", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    httpRateLimitWindowMs: 10_000,
    httpRateLimitMax: 25,
    authRateLimitMax: 10,
    roomTtlMs: 80,
    launchTtlMs: 80,
    sessionIdleTimeoutMs: 80,
    cleanupIntervalMs: 30,
  });

  try {
    const addr = await server.start();
    const p1 = new SimulatedWiiClient(addr.httpUrl);
    const p2 = new SimulatedWiiClient(addr.httpUrl);
    await p1.authenticate();
    await p2.authenticate();

    // Create room and let it expire via idle cleanup timer
    const created = await p1.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Idle Test",
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(created.status, 201);
    const roomId = created.json.room.id;

    await new Promise((r) => setTimeout(r, 170));
    const afterExpiry = await p1.req("GET", `/v1/rooms/${roomId}`);
    assert.equal(afterExpiry.status, 404);
    assert.equal(server.lobby.getStats().total_rooms, 0);

    // Trigger HTTP rate limit (429) cleanly
    let saw429 = false;
    for (let i = 0; i < 30; i++) {
      const r = await p1.req("GET", "/v1/profile");
      if (r.status === 429) {
        assert.equal(r.json.error, "rate_limited");
        saw429 = true;
        break;
      }
    }
    assert.equal(saw429, true, "Expected HTTP rate limiter to return 429");
  } finally {
    await server.close();
  }
});

test("Active UDP session idle expiry, UDP rate limiting, live block-kick, and IP ban enforcement", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    adminKey: "admin-key-2",
    roomTtlMs: 5000,
    launchTtlMs: 5000,
    sessionIdleTimeoutMs: 100,
    cleanupIntervalMs: 30,
    udpMaxPpsPerPeer: 5,
    udpBurstPerPeer: 4,
  });

  const peers = [];
  try {
    const addr = await server.start();
    const p1 = new SimulatedWiiClient(addr.httpUrl);
    const p2 = new SimulatedWiiClient(addr.httpUrl);
    await p1.authenticate();
    await p2.authenticate();
    await p1.setProfile({ tag: "HOST_ONE", color: "gold", icon: "crt", region: "US-E" });
    await p2.setProfile({ tag: "GUEST_TWO", color: "green", icon: "pad", region: "US-E" });

    // Friend each other, join room, then host blocks guest -> guest auto-kicked & friendship severed
    await p1.req("POST", "/v1/friends", { handle: p2.profile.handle });
    const rm1 = (
      await p1.req("POST", "/v1/rooms", {
        visibility: "public",
        system: "nes",
        engine: "fceugx",
        title: "Contra Live Block",
        rom_sha256: CONTRA_SHA256,
      })
    ).json.room;
    await p2.req("POST", "/v1/rooms/join", { room_id: rm1.id, rom_sha256: CONTRA_SHA256 });
    const blk = await p1.req("POST", "/v1/blocks", { player_id: p2.profile.player_id });
    assert.equal(blk.status, 201);

    const rm1After = await p1.req("GET", `/v1/rooms/${rm1.id}`);
    assert.equal(rm1After.json.room.players.length, 1);
    const friendsAfter = await p1.req("GET", "/v1/friends");
    assert.equal(friendsAfter.json.friends.length, 0);

    // Unblock restores access in a new room
    const unblk = await p1.req("DELETE", `/v1/blocks/${p2.profile.player_id}`);
    assert.equal(unblk.status, 200);
    assert.equal(unblk.json.removed, true);

    const rm2 = (
      await p1.req("POST", "/v1/rooms", {
        visibility: "public",
        system: "nes",
        engine: "fceugx",
        title: "Contra UDP Timeout",
        rom_sha256: CONTRA_SHA256,
      })
    ).json.room;
    await p2.req("POST", "/v1/rooms/join", { room_id: rm2.id, rom_sha256: CONTRA_SHA256 });
    await p1.req("POST", `/v1/rooms/${rm2.id}/ready`, { ready: true });
    const p2Launch = (await p2.req("POST", `/v1/rooms/${rm2.id}/ready`, { ready: true })).json.room.launch;
    const p1Launch = (await p1.req("GET", `/v1/rooms/${rm2.id}`)).json.room.launch;

    const u1 = new SimulatedUdpPeer(p1Launch);
    const u2 = new SimulatedUdpPeer(p2Launch);
    peers.push(u1, u2);
    await u1.bind();
    await u2.bind();

    // Pair over UDP
    await u1.send({ type: PKT_TYPE.HELLO });
    await u1.recv();
    await u2.send({ type: PKT_TYPE.HELLO });
    await Promise.all([u2.recv(), u1.recv()]);

    // Burst flood above udpBurstPerPeer=4 -> relay drops excess packets
    for (let i = 0; i < 12; i++) {
      await u1.send({ type: PKT_TYPE.INPUT, frame: i + 1, count: 1, payload: Buffer.from([i, 0, 0, 0, 0, 0, 0, 0]) });
    }
    await new Promise((r) => setTimeout(r, 30));
    assert.ok(server.relay.getStats().droppedRateLimited > 0, "Expected UDP rate limiter to drop burst flood");

    // Stop sending packets and verify active session + room automatically expire on idle timeout
    await new Promise((r) => setTimeout(r, 180));
    assert.equal(server.relay.getStats().active_sessions, 0);
    assert.equal(server.lobby.getStats().total_rooms, 0);

    // Admin IP ban blocks HTTP (403) and unban restores access
    const ipBan = await fetch(`${addr.httpUrl}/v1/admin/ban`, {
      method: "POST",
      headers: { "Content-Type": "application/json", "X-Admin-Key": "admin-key-2" },
      body: JSON.stringify({ ip: "127.0.0.1", reason: "ip-ban-test" }),
    });
    assert.equal(ipBan.status, 201);
    const blockedReq = await p1.req("GET", "/v1/profile");
    assert.equal(blockedReq.status, 403);
    assert.equal(blockedReq.json.error, "banned");

    const ipUnban = await fetch(`${addr.httpUrl}/v1/admin/ban`, {
      method: "DELETE",
      headers: { "Content-Type": "application/json", "X-Admin-Key": "admin-key-2" },
      body: JSON.stringify({ ip: "127.0.0.1" }),
    });
    assert.equal(ipUnban.status, 200);
    const restoredReq = await p1.req("GET", "/v1/profile");
    assert.equal(restoredReq.status, 200);
  } finally {
    for (const p of peers) await p.close();
    await server.close();
  }
});

test("CLI entrypoint starts cleanly, serves /v1/health, and exits cleanly on SIGTERM with zero orphans", async () => {
  const { spawn } = await import("node:child_process");
  const child = spawn(process.execPath, ["src/index.mjs"], {
    cwd: new URL("..", import.meta.url),
    env: {
      ...process.env,
      HTTP_HOST: "127.0.0.1",
      HTTP_PORT: "0",
      UDP_HOST: "127.0.0.1",
      UDP_PORT: "0",
      DB_PATH: ":memory:",
    },
    stdio: ["ignore", "pipe", "pipe"],
  });

  try {
    const line = await new Promise((resolve, reject) => {
      let buf = "";
      const timer = setTimeout(() => reject(new Error("CLI startup timeout")), 4000);
      child.stdout.on("data", (chunk) => {
        buf += chunk.toString("utf8");
        if (buf.includes("listening HTTP=")) {
          clearTimeout(timer);
          resolve(buf);
        }
      });
      child.once("exit", (code) => {
        clearTimeout(timer);
        reject(new Error(`CLI exited early with code ${code}`));
      });
    });

    const m = /listening HTTP=http:\/\/127\.0\.0\.1:(\d+) UDP=127\.0\.0\.1:(\d+)/.exec(line);
    assert.ok(m, `Unexpected startup line: ${line}`);
    const httpPort = Number(m[1]);
    const udpPort = Number(m[2]);

    const res = await fetch(`http://127.0.0.1:${httpPort}/v1/health`);
    assert.equal(res.status, 200);
    const json = await res.json();
    assert.equal(json.ok, true);
    assert.equal(json.relay_udp_port, udpPort);

    child.kill("SIGTERM");
    const exitCode = await new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error("CLI shutdown timeout")), 4000);
      child.once("exit", (code) => {
        clearTimeout(timer);
        resolve(code);
      });
    });
    assert.equal(exitCode, 0);
  } finally {
    if (child.exitCode === null) {
      child.kill("SIGKILL");
    }
  }
});

test("SNES end-to-end: system=all|nes|snes filtering, SNES9XGX ROM SHA-256 matching, and 16-bit/38-byte UDP relay alongside NES", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    cleanupIntervalMs: 60_000,
  });

  const peersToClose = [];
  try {
    const addr = await server.start();
    const nesHost = new SimulatedWiiClient(addr.httpUrl);
    const snesHost = new SimulatedWiiClient(addr.httpUrl);
    const snesGuest = new SimulatedWiiClient(addr.httpUrl);

    await nesHost.authenticate();
    await snesHost.authenticate();
    await snesGuest.authenticate();
    await nesHost.setProfile({ tag: "NES_P1", color: "gold", icon: "crt", region: "US-E" });
    await snesHost.setProfile({ tag: "SNES_P1", color: "purple", icon: "cart", region: "US-E" });
    await snesGuest.setProfile({ tag: "SNES_P2", color: "cyan", icon: "pad", region: "US-E" });

    const smwSha = crypto.createHash("sha256").update("smw-usa-headerless-snes-fixture").digest("hex");
    const wrongSnesSha = crypto.createHash("sha256").update("smw-wrong-dump").digest("hex");

    // Create 1 NES room + 1 SNES room
    const nesRm = await nesHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Contra",
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(nesRm.status, 201);
    assert.equal(nesRm.json.room.input_bytes, 1);

    const snesRm = await snesHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "snes",
      engine: "snes9xgx",
      title: "Super Mario World",
      rom_sha256: smwSha,
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(snesRm.status, 201);
    const room = snesRm.json.room;
    assert.equal(room.system, "snes");
    assert.equal(room.engine, "snes9xgx");
    assert.equal(room.input_bytes, 2);

    // Filter ?system=all|nes|snes
    const listAll = await snesGuest.req("GET", "/v1/rooms?system=all");
    assert.equal(listAll.json.rooms.length, 2);
    const listNes = await snesGuest.req("GET", "/v1/rooms?system=nes");
    assert.equal(listNes.json.rooms.length, 1);
    assert.equal(listNes.json.rooms[0].system, "nes");
    const listSnes = await snesGuest.req("GET", "/v1/rooms?system=snes");
    assert.equal(listSnes.json.rooms.length, 1);
    assert.equal(listSnes.json.rooms[0].system, "snes");
    assert.equal(listSnes.json.rooms[0].engine, "snes9xgx");

    // SNES ROM SHA-256 mismatch -> 409, then match -> 200
    const badJoin = await snesGuest.req("POST", "/v1/rooms/join", {
      code: room.code,
      rom_sha256: wrongSnesSha,
    });
    assert.equal(badJoin.status, 409);
    assert.equal(badJoin.json.error, "rom_mismatch");
    assert.equal(badJoin.json.system, "snes");
    assert.equal(badJoin.json.engine, "snes9xgx");

    const okJoin = await snesGuest.req("POST", "/v1/rooms/join", {
      code: room.code,
      rom_sha256: smwSha,
    });
    assert.equal(okJoin.status, 200);

    // Ready -> launch block carries snes/snes9xgx + input_bytes=2
    await snesHost.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const gReady = await snesGuest.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const p2Launch = gReady.json.room.launch;
    const p1Launch = (await snesHost.req("GET", `/v1/rooms/${room.id}`)).json.room.launch;
    assert.equal(p1Launch.system, "snes");
    assert.equal(p1Launch.engine, "snes9xgx");
    assert.equal(p1Launch.input_bytes, 2);
    assert.equal(p2Launch.input_bytes, 2);

    // Real 16-bit/2-byte-per-player (38-byte) SNES UDP relay exchange
    const peer1 = new SimulatedUdpPeer(p1Launch);
    const peer2 = new SimulatedUdpPeer(p2Launch);
    peersToClose.push(peer1, peer2);
    await peer1.bind();
    await peer2.bind();

    await peer1.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await peer1.recv();
    await peer2.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await Promise.all([peer2.recv(), peer1.recv()]);

    for (let f = 1; f <= 12; f++) {
      // 16-bit SNES masks (B/Y/SELECT/START/D-pad/A/X/L/R in bits 4..15)
      const p1Words = [0x8000 | ((f & 0xf) << 4), 0x4080, 0x0800, 0x0100, 0x0020, 0x0010, 0x1000, 0x0000];
      const p2Words = [0x00c0 | ((f & 0xf) << 8), 0x2000, 0x0400, 0x0200, 0x0030, 0x8040, 0x0000, 0x0000];
      await peer1.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeSnesInputs(p1Words),
      });
      await peer2.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeSnesInputs(p2Words),
      });
      const [rxAt2, rxAt1] = await Promise.all([peer2.recv(), peer1.recv()]);
      assert.equal(rxAt2.validAuth, true);
      assert.equal(rxAt2.raw.length, PKT_SNES_INPUT_LEN);
      assert.equal(rxAt2.pkt.inputBytes, 2);
      assert.deepEqual(decodeSnesInputs(rxAt2.pkt.payload, rxAt2.pkt.count), p1Words);

      assert.equal(rxAt1.validAuth, true);
      assert.equal(rxAt1.raw.length, PKT_SNES_INPUT_LEN);
      assert.equal(rxAt1.pkt.inputBytes, 2);
      assert.deepEqual(decodeSnesInputs(rxAt1.pkt.payload, rxAt1.pkt.count), p2Words);
    }

    // Clean BYE teardown
    await peer1.send({ type: PKT_TYPE.BYE, frame: 13, cmd: CMD_FLAGS.LEAVE });
    const rxBye = await peer2.recv();
    assert.equal(rxBye.pkt.type, PKT_TYPE.BYE);
    assert.equal(server.relay.getStats().active_sessions, 0);
  } finally {
    for (const p of peersToClose) await p.close();
    await server.close();
  }
});
test("Genesis end-to-end: system=all|nes|snes|genesis filtering, GenPlusGX ROM SHA-256 matching, and 16-bit 6-button UDP relay alongside NES & SNES", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    cleanupIntervalMs: 60_000,
  });

  const peersToClose = [];
  try {
    const addr = await server.start();
    const nesHost = new SimulatedWiiClient(addr.httpUrl);
    const snesHost = new SimulatedWiiClient(addr.httpUrl);
    const genHost = new SimulatedWiiClient(addr.httpUrl);
    const genGuest = new SimulatedWiiClient(addr.httpUrl);

    await nesHost.authenticate();
    await snesHost.authenticate();
    await genHost.authenticate();
    await genGuest.authenticate();
    await nesHost.setProfile({ tag: "NES_P1", color: "gold", icon: "crt", region: "US-E" });
    await snesHost.setProfile({ tag: "SNES_P1", color: "purple", icon: "cart", region: "US-E" });
    await genHost.setProfile({ tag: "GEN_P1", color: "blue", icon: "bolt", region: "US-E" });
    await genGuest.setProfile({ tag: "GEN_P2", color: "cyan", icon: "pad", region: "US-E" });

    const smwSha = crypto.createHash("sha256").update("smw-usa-headerless-snes-fixture").digest("hex");
    const sonic2Sha = crypto.createHash("sha256").update("sonic2-world-genesis-canonical-fixture").digest("hex");
    const wrongGenSha = crypto.createHash("sha256").update("sonic2-wrong-dump").digest("hex");

    // Create 1 NES + 1 SNES + 1 Genesis room
    const nesRm = await nesHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "nes",
      engine: "fceugx",
      title: "Contra",
      rom_sha256: CONTRA_SHA256,
    });
    assert.equal(nesRm.status, 201);
    assert.equal(nesRm.json.room.input_bytes, 1);

    const snesRm = await snesHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "snes",
      engine: "snes9xgx",
      title: "Super Mario World",
      rom_sha256: smwSha,
    });
    assert.equal(snesRm.status, 201);
    assert.equal(snesRm.json.room.input_bytes, 2);

    const genRm = await genHost.req("POST", "/v1/rooms", {
      visibility: "public",
      system: "genesis",
      engine: "genplus-gx",
      title: "Sonic The Hedgehog 2",
      rom_sha256: sonic2Sha,
      region: "US-E",
      video_timing: "ntsc",
      mode: "lockstep",
      delay: 2,
    });
    assert.equal(genRm.status, 201);
    const room = genRm.json.room;
    assert.equal(room.system, "genesis");
    assert.equal(room.engine, "genplus-gx");
    assert.equal(room.input_bytes, 2);

    // Filter ?system=all|nes|snes|genesis
    const listAll = await genGuest.req("GET", "/v1/rooms?system=all");
    assert.equal(listAll.json.rooms.length, 3);
    const listNes = await genGuest.req("GET", "/v1/rooms?system=nes");
    assert.equal(listNes.json.rooms.length, 1);
    assert.equal(listNes.json.rooms[0].system, "nes");
    const listSnes = await genGuest.req("GET", "/v1/rooms?system=snes");
    assert.equal(listSnes.json.rooms.length, 1);
    assert.equal(listSnes.json.rooms[0].system, "snes");
    const listGen = await genGuest.req("GET", "/v1/rooms?system=genesis");
    assert.equal(listGen.json.rooms.length, 1);
    assert.equal(listGen.json.rooms[0].system, "genesis");
    assert.equal(listGen.json.rooms[0].engine, "genplus-gx");
    assert.equal(listGen.json.rooms[0].input_bytes, 2);

    // Genesis ROM SHA-256 mismatch -> 409, then match -> 200
    const badJoin = await genGuest.req("POST", "/v1/rooms/join", {
      code: room.code,
      rom_sha256: wrongGenSha,
    });
    assert.equal(badJoin.status, 409);
    assert.equal(badJoin.json.error, "rom_mismatch");
    assert.equal(badJoin.json.system, "genesis");
    assert.equal(badJoin.json.engine, "genplus-gx");

    const okJoin = await genGuest.req("POST", "/v1/rooms/join", {
      code: room.code,
      rom_sha256: sonic2Sha,
    });
    assert.equal(okJoin.status, 200);

    // Ready -> launch block carries genesis/genplus-gx + input_bytes=2
    await genHost.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const gReady = await genGuest.req("POST", `/v1/rooms/${room.id}/ready`, { ready: true });
    const p2Launch = gReady.json.room.launch;
    const p1Launch = (await genHost.req("GET", `/v1/rooms/${room.id}`)).json.room.launch;
    assert.equal(p1Launch.system, "genesis");
    assert.equal(p1Launch.engine, "genplus-gx");
    assert.equal(p1Launch.input_bytes, 2);
    assert.equal(p2Launch.input_bytes, 2);

    // Real 16-bit 6-button (38-byte) Genesis UDP relay exchange
    const peer1 = new SimulatedUdpPeer(p1Launch);
    const peer2 = new SimulatedUdpPeer(p2Launch);
    peersToClose.push(peer1, peer2);
    await peer1.bind();
    await peer2.bind();

    await peer1.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await peer1.recv();
    await peer2.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await Promise.all([peer2.recv(), peer1.recv()]);

    for (let f = 1; f <= 12; f++) {
      // 16-bit Genesis 6-button masks (UP..MODE in bits 0..11)
      const p1Words = [
        GENESIS_PAD_BITS.RIGHT | GENESIS_PAD_BITS.B | ((f & 1) ? GENESIS_PAD_BITS.C : 0),
        GENESIS_PAD_BITS.A | GENESIS_PAD_BITS.START,
        GENESIS_PAD_BITS.X | GENESIS_PAD_BITS.Y | GENESIS_PAD_BITS.Z,
        GENESIS_PAD_BITS.MODE,
        GENESIS_PAD_BITS.UP | GENESIS_PAD_BITS.LEFT,
        GENESIS_PAD_BITS.DOWN | GENESIS_PAD_BITS.C,
        0x0000,
        0x0fff,
      ];
      const p2Words = [
        GENESIS_PAD_BITS.LEFT | GENESIS_PAD_BITS.C | ((f & 1) ? GENESIS_PAD_BITS.X : 0),
        GENESIS_PAD_BITS.B | GENESIS_PAD_BITS.Y,
        GENESIS_PAD_BITS.Z | GENESIS_PAD_BITS.MODE,
        GENESIS_PAD_BITS.START,
        GENESIS_PAD_BITS.DOWN | GENESIS_PAD_BITS.RIGHT,
        GENESIS_PAD_BITS.UP | GENESIS_PAD_BITS.A,
        0x0555,
        0x0aaa,
      ];
      await peer1.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeGenesisInputs(p1Words),
      });
      await peer2.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeGenesisInputs(p2Words),
      });
      const [rxAt2, rxAt1] = await Promise.all([peer2.recv(), peer1.recv()]);
      assert.equal(rxAt2.validAuth, true);
      assert.equal(rxAt2.raw.length, PKT_GENESIS_INPUT_LEN);
      assert.equal(rxAt2.pkt.inputBytes, 2);
      assert.deepEqual(decodeGenesisInputs(rxAt2.pkt.payload, rxAt2.pkt.count), p1Words);

      assert.equal(rxAt1.validAuth, true);
      assert.equal(rxAt1.raw.length, PKT_GENESIS_INPUT_LEN);
      assert.equal(rxAt1.pkt.inputBytes, 2);
      assert.deepEqual(decodeGenesisInputs(rxAt1.pkt.payload, rxAt1.pkt.count), p2Words);
    }

    // Clean BYE teardown
    await peer1.send({ type: PKT_TYPE.BYE, frame: 13, cmd: CMD_FLAGS.LEAVE });
    const rxBye = await peer2.recv();
    assert.equal(rxBye.pkt.type, PKT_TYPE.BYE);
    assert.equal(server.relay.getStats().active_sessions, 0);
  } finally {
    for (const p of peersToClose) await p.close();
    await server.close();
  }
});

test("Arcade & TATE end-to-end: all 9 wired-in slots, ?system=all|nes|snes|genesis|arcade|tate, ZIP SHA-256 + optional BIOS/orientation, and 16-bit Arcade UDP relay", async () => {
  const server = createScanlineServer({
    httpHost: "127.0.0.1",
    httpPort: 0,
    udpHost: "127.0.0.1",
    udpPort: 0,
    relayPublicHost: "127.0.0.1",
    dbPath: ":memory:",
    cleanupIntervalMs: 60_000,
  });

  const peersToClose = [];
  try {
    const addr = await server.start();
    const hosts = [];
    for (let i = 0; i < 6; i++) {
      const c = new SimulatedWiiClient(addr.httpUrl);
      await c.authenticate();
      await c.setProfile({ tag: `ARC_H${i + 1}`, color: "orange", icon: "crt", region: "US-E" });
      hosts.push(c);
    }
    const guest = new SimulatedWiiClient(addr.httpUrl);
    await guest.authenticate();
    await guest.setProfile({ tag: "ARC_P2", color: "cyan", icon: "pad", region: "US-E" });

    const sha = (s) => crypto.createHash("sha256").update(s).digest("hex");
    const neogeoBiosSha = sha("neogeo-bios-zip-fixture");
    const wrongBiosSha = sha("wrong-bios-zip-fixture");

    // Verify orientation mismatch & unwired emulator rejection
    const badOrient = await hosts[0].req("POST", "/v1/rooms", {
      visibility: "public",
      system: "tate",
      engine: "fbalpha2012",
      orientation: "horizontal",
      title: "DoDonPachi",
      rom_sha256: sha("ddp.zip"),
    });
    assert.equal(badOrient.status, 400);
    assert.equal(badOrient.json.error, "invalid_orientation");

    const badNeoTate = await hosts[0].req("POST", "/v1/rooms", {
      visibility: "public",
      system: "tate",
      engine: "fbalpha2012_neogeo",
      title: "Metal Slug",
      rom_sha256: sha("mslug.zip"),
    });
    assert.equal(badNeoTate.status, 400);
    assert.equal(badNeoTate.json.error, "unsupported_engine");

    const badFbNeo = await hosts[0].req("POST", "/v1/rooms", {
      visibility: "public",
      system: "arcade",
      engine: "fbneo",
      title: "Invalid Core",
      rom_sha256: sha("invalid.zip"),
    });
    assert.equal(badFbNeo.status, 400);
    assert.equal(badFbNeo.json.error, "unsupported_engine");

    // Create 5 Horizontal Arcade rooms across all 5 wired-in engines + 1 TATE room
    const arcadeSpecs = [
      { system: "arcade", engine: "fbalpha2012_cps1", title: "Final Fight", sha: sha("ffight.zip") },
      { system: "arcade", engine: "fbalpha2012_cps2", title: "Marvel vs Capcom", sha: sha("mvsc.zip") },
      {
        system: "arcade",
        engine: "fbalpha2012_neogeo",
        title: "Metal Slug",
        sha: sha("mslug.zip"),
        bios_name: "neogeo.zip",
        bios_sha256: neogeoBiosSha,
      },
      { system: "arcade", engine: "fbalpha2012", title: "Teenage Mutant Ninja Turtles", sha: sha("tmnt.zip") },
      { system: "arcade", engine: "mame2003_plus", title: "Simpsons Arcade", sha: sha("simpsons.zip") },
      { system: "tate", engine: "fbalpha2012", title: "DoDonPachi", sha: sha("ddonpach.zip") },
    ];

    const createdRooms = [];
    for (let i = 0; i < arcadeSpecs.length; i++) {
      const sp = arcadeSpecs[i];
      const r = await hosts[i].req("POST", "/v1/rooms", {
        visibility: "public",
        system: sp.system,
        engine: sp.engine,
        title: sp.title,
        rom_sha256: sp.sha,
        ...(sp.bios_name ? { bios_name: sp.bios_name, bios_sha256: sp.bios_sha256 } : {}),
        region: "US-E",
        video_timing: "ntsc",
        mode: "lockstep",
        delay: 2,
      });
      assert.equal(r.status, 201, `Failed creating ${sp.system}/${sp.engine}`);
      assert.equal(r.json.room.system, sp.system);
      assert.equal(r.json.room.engine, sp.engine);
      assert.equal(r.json.room.input_bytes, 2);
      assert.equal(r.json.room.orientation, sp.system === "tate" ? "tate" : "horizontal");
      createdRooms.push(r.json.room);
    }

    // Also verify the other 3 TATE engines (cps1, cps2, mame2003_plus) create & clean up cleanly
    for (const tateEng of ["fbalpha2012_cps1", "fbalpha2012_cps2", "mame2003_plus"]) {
      const tr = await guest.req("POST", "/v1/rooms", {
        visibility: "private",
        system: "tate",
        engine: tateEng,
        title: `TATE ${tateEng}`,
        rom_sha256: sha(`tate-${tateEng}.zip`),
      });
      assert.equal(tr.status, 201);
      assert.equal(tr.json.room.orientation, "tate");
      assert.equal(tr.json.room.input_bytes, 2);
      await guest.req("POST", `/v1/rooms/${tr.json.room.id}/leave`);
    }

    // Verify ?system=all|arcade|tate|nes & ?engine=... & ?orientation=tate
    const listAll = await guest.req("GET", "/v1/rooms?system=all");
    assert.equal(listAll.json.rooms.length, 6);
    const listArc = await guest.req("GET", "/v1/rooms?system=arcade");
    assert.equal(listArc.json.rooms.length, 5);
    const listTate = await guest.req("GET", "/v1/rooms?system=tate");
    assert.equal(listTate.json.rooms.length, 1);
    assert.equal(listTate.json.rooms[0].orientation, "tate");
    const listCps2 = await guest.req("GET", "/v1/rooms?system=arcade&engine=fbalpha2012_cps2");
    assert.equal(listCps2.json.rooms.length, 1);
    assert.equal(listCps2.json.rooms[0].title, "Marvel vs Capcom");
    const listOrientTate = await guest.req("GET", "/v1/rooms?orientation=tate");
    assert.equal(listOrientTate.json.rooms.length, 1);

    // Neo Geo room: wrong ZIP SHA -> 409 rom_mismatch; right ZIP + wrong BIOS -> 409 bios_mismatch; right both -> 200
    const neoRoom = createdRooms[2];
    const badZip = await guest.req("POST", "/v1/rooms/join", {
      code: neoRoom.code,
      rom_sha256: sha("other.zip"),
    });
    assert.equal(badZip.status, 409);
    assert.equal(badZip.json.error, "rom_mismatch");
    assert.equal(badZip.json.bios_name, "neogeo.zip");

    const badBios = await guest.req("POST", "/v1/rooms/join", {
      code: neoRoom.code,
      rom_sha256: sha("mslug.zip"),
      bios_sha256: wrongBiosSha,
    });
    assert.equal(badBios.status, 409);
    assert.equal(badBios.json.error, "bios_mismatch");
    assert.equal(badBios.json.expected_bios_sha256, neogeoBiosSha);

    const okNeo = await guest.req("POST", "/v1/rooms/join", {
      code: neoRoom.code,
      rom_sha256: sha("mslug.zip"),
      bios_sha256: neogeoBiosSha,
    });
    assert.equal(okNeo.status, 200);
    await guest.req("POST", `/v1/rooms/${neoRoom.id}/leave`);

    // Join TATE room -> ready -> launch block (orientation="tate", input_bytes=2) -> real 16-bit Arcade UDP relay!
    const tateRoom = createdRooms[5];
    const okTate = await guest.req("POST", "/v1/rooms/join", {
      code: tateRoom.code,
      rom_sha256: sha("ddonpach.zip"),
    });
    assert.equal(okTate.status, 200);
    await hosts[5].req("POST", `/v1/rooms/${tateRoom.id}/ready`, { ready: true });
    const gReady = await guest.req("POST", `/v1/rooms/${tateRoom.id}/ready`, { ready: true });
    const p2Launch = gReady.json.room.launch;
    const p1Launch = (await hosts[5].req("GET", `/v1/rooms/${tateRoom.id}`)).json.room.launch;
    assert.equal(p1Launch.system, "tate");
    assert.equal(p1Launch.engine, "fbalpha2012");
    assert.equal(p1Launch.orientation, "tate");
    assert.equal(p1Launch.input_bytes, 2);
    assert.equal(p2Launch.orientation, "tate");

    const peer1 = new SimulatedUdpPeer(p1Launch);
    const peer2 = new SimulatedUdpPeer(p2Launch);
    peersToClose.push(peer1, peer2);
    await peer1.bind();
    await peer2.bind();

    await peer1.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await peer1.recv();
    await peer2.send({ type: PKT_TYPE.HELLO, frame: 0 });
    await Promise.all([peer2.recv(), peer1.recv()]);

    for (let f = 1; f <= 12; f++) {
      const p1Words = [
        ARCADE_PAD_BITS.UP | ARCADE_PAD_BITS.B1 | ((f & 1) ? ARCADE_PAD_BITS.B2 : 0),
        ARCADE_PAD_BITS.RIGHT | ARCADE_PAD_BITS.B3 | ARCADE_PAD_BITS.B6,
        ARCADE_PAD_BITS.COIN | ARCADE_PAD_BITS.START,
        ARCADE_PAD_BITS.DOWN | ARCADE_PAD_BITS.B4 | ARCADE_PAD_BITS.B5,
        0x0fff,
        0x0000,
        ARCADE_PAD_BITS.LEFT | ARCADE_PAD_BITS.B1,
        ARCADE_PAD_BITS.START,
      ];
      const p2Words = [
        ARCADE_PAD_BITS.DOWN | ARCADE_PAD_BITS.B1 | ((f & 1) ? ARCADE_PAD_BITS.B4 : 0),
        ARCADE_PAD_BITS.LEFT | ARCADE_PAD_BITS.B2 | ARCADE_PAD_BITS.B5,
        ARCADE_PAD_BITS.START,
        ARCADE_PAD_BITS.UP | ARCADE_PAD_BITS.B3 | ARCADE_PAD_BITS.B6,
        0x0aaa,
        0x0555,
        ARCADE_PAD_BITS.COIN,
        0x0000,
      ];
      await peer1.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeArcadeInputs(p1Words),
      });
      await peer2.send({
        type: PKT_TYPE.INPUT,
        frame: f,
        ackFrame: f - 1,
        count: 8,
        cmd: CMD_FLAGS.INPUT_16BIT,
        payload: encodeArcadeInputs(p2Words),
      });
      const [rxAt2, rxAt1] = await Promise.all([peer2.recv(), peer1.recv()]);
      assert.equal(rxAt2.validAuth, true);
      assert.equal(rxAt2.raw.length, PKT_ARCADE_INPUT_LEN);
      assert.equal(rxAt2.pkt.inputBytes, 2);
      assert.deepEqual(decodeArcadeInputs(rxAt2.pkt.payload, rxAt2.pkt.count), p1Words);

      assert.equal(rxAt1.validAuth, true);
      assert.equal(rxAt1.raw.length, PKT_ARCADE_INPUT_LEN);
      assert.equal(rxAt1.pkt.inputBytes, 2);
      assert.deepEqual(decodeArcadeInputs(rxAt1.pkt.payload, rxAt1.pkt.count), p2Words);
    }

    await peer1.send({ type: PKT_TYPE.BYE, frame: 13, cmd: CMD_FLAGS.LEAVE });
    const rxBye = await peer2.recv();
    assert.equal(rxBye.pkt.type, PKT_TYPE.BYE);
    assert.equal(server.relay.getStats().active_sessions, 0);
  } finally {
    for (const p of peersToClose) await p.close();
    await server.close();
  }
});
