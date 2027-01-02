import test from "node:test";
import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { AUTH_CHALLENGE_PREFIX } from "../src/crypto.mjs";
import { createScanlineServer } from "../src/server.mjs";

function generateEd25519Identity() {
  const { publicKey, privateKey } = crypto.generateKeyPairSync("ed25519");
  const spki = publicKey.export({ type: "spki", format: "der" });
  const pubHex = spki.subarray(spki.length - 32).toString("hex");
  return {
    pubHex,
    signChallenge(challengeHex) {
      const msg = Buffer.from(AUTH_CHALLENGE_PREFIX + challengeHex, "utf8");
      return crypto.sign(null, msg, privateKey).toString("hex");
    },
  };
}

async function api(baseUrl, method, route, { token = null, headers = {}, body = null } = {}) {
  const h = { ...headers };
  if (token) h.Authorization = `Bearer ${token}`;
  let payload;
  if (body !== null) {
    h["Content-Type"] = "application/json";
    payload = JSON.stringify(body);
  }
  const res = await fetch(`${baseUrl}${route}`, { method, headers: h, body: payload });
  const text = await res.text();
  let json = null;
  try {
    json = JSON.parse(text);
  } catch {
    json = null;
  }
  return { status: res.status, headers: res.headers, json, text };
}

async function authenticateClient(baseUrl, tag = null) {
  const id = generateEd25519Identity();
  const ch = await api(baseUrl, "POST", "/v1/auth/challenge", { body: { pubkey: id.pubHex } });
  assert.equal(ch.status, 200);
  const sig = id.signChallenge(ch.json.challenge);
  const ver = await api(baseUrl, "POST", "/v1/auth/verify", {
    body: { pubkey: id.pubHex, challenge: ch.json.challenge, signature: sig },
  });
  assert.equal(ver.status, 200);
  const token = ver.json.access_token;
  let profile = ver.json.profile;
  if (tag) {
    const upd = await api(baseUrl, "PUT", "/v1/profile", {
      token,
      body: { tag, region: "US-E" },
    });
    assert.equal(upd.status, 200);
    profile = upd.json.profile;
  }
  return { id, token, profile };
}

test("Scanline Lounge v1: scrollback (40-msg cap), since cursor polling, and #lobby vs #room isolation", async () => {
  const srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath: ":memory:",
    adminKey: "test-lounge-secret",
    loungeChatMinIntervalMs: 0,
    loungeChatBurstMax: 200,
    loungeDuplicateWindowMs: 0,
    httpRateLimitMax: 500,
  });
  const addr = await srv.start();
  try {
    // Initial empty lounge
    const init = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby&nick=JOEL&status=lobby&region=US-E&client_id=wii-joel");
    assert.equal(init.status, 200);
    assert.equal(init.json.ok, true);
    assert.equal(init.json.channel, "lobby");
    assert.equal(init.json.announcement, "");
    assert.deepEqual(init.json.announcements, []);
    assert.equal(init.json.next_id, 0);
    assert.deepEqual(init.json.messages, []);
    assert.equal(init.json.online_count, 1);
    assert.equal(init.json.online[0].nick, "JOEL");
    assert.equal(init.json.online[0].status, "lobby");
    assert.equal(init.json.online[0].region, "US-E");

    // Post 45 messages to #lobby -> scrollback caps at latest 40
    for (let i = 1; i <= 45; i++) {
      const r = await api(addr.httpUrl, "POST", "/v1/chat", {
        body: {
          channel: "lobby",
          nick: "JOEL",
          text: `Lobby message #${i}`,
          client_id: "wii-joel",
        },
      });
      assert.equal(r.status, 201);
      assert.equal(r.json.message.id, i);
      assert.equal(r.json.message.kind, "chat");
    }

    const full = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby&since=0");
    assert.equal(full.status, 200);
    assert.equal(full.json.messages.length, 40);
    assert.equal(full.json.messages[0].id, 6);
    assert.equal(full.json.messages[39].id, 45);
    assert.equal(full.json.next_id, 45);

    // Cursor poll with since=45 -> 0 new messages
    const none = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby&since=45");
    assert.equal(none.status, 200);
    assert.equal(none.json.messages.length, 0);
    assert.equal(none.json.next_id, 45);

    // Post to #room:abc12345 and #room:def67890 -> strictly isolated from #lobby and from each other
    const rA = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "room:abc12345", nick: "PLAYER1", text: "Room A secret chat", client_id: "wii-a" },
    });
    assert.equal(rA.status, 201);
    assert.equal(rA.json.message.id, 46);
    assert.equal(rA.json.message.room_id, "abc12345");

    const rB = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "#room:def67890", nick: "PLAYER2", text: "Room B secret chat", client_id: "wii-b" },
    });
    assert.equal(rB.status, 201);
    assert.equal(rB.json.message.id, 47);

    // #lobby since=45 must NOT see room messages
    const lobbyDelta = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby&since=45");
    assert.equal(lobbyDelta.status, 200);
    assert.equal(lobbyDelta.json.messages.length, 0);
    assert.equal(lobbyDelta.json.next_id, 47);

    // #room:abc12345 only sees Room A message
    const roomA = await api(addr.httpUrl, "GET", "/v1/lounge?channel=room:abc12345&since=0");
    assert.equal(roomA.status, 200);
    assert.equal(roomA.json.channel, "room:abc12345");
    assert.equal(roomA.json.messages.length, 1);
    assert.equal(roomA.json.messages[0].text, "Room A secret chat");

    // #room:def67890 only sees Room B message
    const roomB = await api(addr.httpUrl, "GET", "/v1/lounge?channel=room:def67890&since=0");
    assert.equal(roomB.status, 200);
    assert.equal(roomB.json.messages.length, 1);
    assert.equal(roomB.json.messages[0].text, "Room B secret chat");

    // New lobby message arrives -> since=45 returns ONLY that new message
    const m48 = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "#lobby", nick: "JOEL", text: "Back in lobby", client_id: "wii-joel" },
    });
    assert.equal(m48.status, 201);
    assert.equal(m48.json.message.id, 48);

    const lobbyAfter = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby&since=45");
    assert.equal(lobbyAfter.json.messages.length, 1);
    assert.equal(lobbyAfter.json.messages[0].id, 48);
    assert.equal(lobbyAfter.json.messages[0].text, "Back in lobby");

    // Invalid channel rejected
    const badChan = await api(addr.httpUrl, "GET", "/v1/lounge?channel=../../etc/passwd");
    assert.equal(badChan.status, 400);
    assert.equal(badChan.json.error, "invalid_channel");
  } finally {
    await srv.close();
  }
});

test("Scanline Lounge v1: auto [ROOM] posts (public only), /me, /invite room cards, /nick, heartbeat, and backwards-compat rooms", async () => {
  const srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath: ":memory:",
    adminKey: "test-lounge-secret",
    loungeChatMinIntervalMs: 0,
    loungeChatBurstMax: 50,
    loungeDuplicateWindowMs: 0,
  });
  const addr = await srv.start();
  try {
    // Health & /healthz backwards compat
    const h1 = await api(addr.httpUrl, "GET", "/v1/health");
    const h2 = await api(addr.httpUrl, "GET", "/healthz");
    assert.equal(h1.status, 200);
    assert.equal(h2.status, 200);
    assert.equal(h1.json.service, "scanline-online");
    assert.equal(h2.json.ok, true);

    const host = await authenticateClient(addr.httpUrl, "JOELHOST");
    const guest = await authenticateClient(addr.httpUrl, "GUEST2P");
    const romSha = "a".repeat(64);

    // 1. Public room creation -> auto-broadcasts [ROOM] into #lobby AND preserves exact v1 room response
    const pubRoom = await api(addr.httpUrl, "POST", "/v1/rooms", {
      token: host.token,
      body: {
        visibility: "public",
        system: "snes",
        engine: "snes9xgx",
        title: "Super Mario Kart GP",
        rom_sha256: romSha,
        region: "US-E",
      },
    });
    assert.equal(pubRoom.status, 201);
    assert.equal(pubRoom.json.room.system, "snes");
    assert.equal(pubRoom.json.room.title, "Super Mario Kart GP");
    const roomId = pubRoom.json.room.id;
    const roomCode = pubRoom.json.room.code;

    // 2. Private room creation -> must NOT auto-broadcast to #lobby
    const privRoom = await api(addr.httpUrl, "POST", "/v1/rooms", {
      token: guest.token,
      body: {
        visibility: "private",
        system: "nes",
        engine: "fceugx",
        title: "Secret Private Match",
        rom_sha256: "b".repeat(64),
        region: "US-E",
      },
    });
    assert.equal(privRoom.status, 201);

    const lounge1 = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(lounge1.status, 200);
    assert.equal(lounge1.json.messages.length, 1);
    const roomMsg = lounge1.json.messages[0];
    assert.equal(roomMsg.kind, "room");
    assert.equal(roomMsg.nick, "JOELHOST");
    assert.equal(roomMsg.room_id, roomId);
    assert.equal(roomMsg.system, "snes");
    assert.equal(roomMsg.title, "Super Mario Kart GP");
    assert.ok(roomMsg.text.includes(roomCode));

    // 3. /me action
    const actRes = await api(addr.httpUrl, "POST", "/v1/chat", {
      token: host.token,
      body: { channel: "lobby", text: "/me grabs the SNES pad" },
    });
    assert.equal(actRes.status, 201);
    assert.equal(actRes.json.message.kind, "action");
    assert.equal(actRes.json.message.nick, "JOELHOST");
    assert.equal(actRes.json.message.text, "grabs the SNES pad");

    // 4. /invite (auto-detects authenticated host's active room & attaches room_id/system/title!)
    const invRes = await api(addr.httpUrl, "POST", "/v1/chat", {
      token: host.token,
      body: { channel: "lobby", text: "/invite Battle Mode 150cc!" },
    });
    assert.equal(invRes.status, 201);
    assert.equal(invRes.json.message.kind, "invite");
    assert.equal(invRes.json.message.room_id, roomId);
    assert.equal(invRes.json.message.system, "snes");
    assert.equal(invRes.json.message.title, "Super Mario Kart GP");
    assert.ok(invRes.json.message.text.includes("Battle Mode 150cc!"));

    // /invite by 4-char code from another client
    const invByCode = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "SPECTATOR", client_id: "wii-spec", text: `/invite ${roomCode}` },
    });
    assert.equal(invByCode.status, 201);
    assert.equal(invByCode.json.message.kind, "invite");
    assert.equal(invByCode.json.message.room_id, roomId);
    assert.equal(invByCode.json.message.system, "snes");

    // /invite with no active room -> 404
    const invNone = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "NOROOM", client_id: "wii-none", text: "/invite" },
    });
    assert.equal(invNone.status, 404);
    assert.equal(invNone.json.error, "room_not_found");

    // 5. /nick command (valid + invalid length + reserved)
    const nickRes = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "SPECTATOR", client_id: "wii-spec", text: "/nick RetroKing99" },
    });
    assert.equal(nickRes.status, 201);
    assert.equal(nickRes.json.nick, "RetroKing99");
    assert.equal(nickRes.json.message.kind, "sys");
    assert.equal(nickRes.json.message.text, "SPECTATOR is now RetroKing99");

    const badNickShort = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "RetroKing99", client_id: "wii-spec", text: "/nick X" },
    });
    assert.equal(badNickShort.status, 400);
    assert.equal(badNickShort.json.error, "invalid_nick");

    const badNickReserved = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "RetroKing99", client_id: "wii-spec", text: "/nick ADMIN" },
    });
    assert.equal(badNickReserved.status, 400);
    assert.equal(badNickReserved.json.error, "reserved_nick");

    // 6. Heartbeat via POST /v1/chat and POST /v1/lounge/heartbeat
    const hb1 = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: {
        kind: "heartbeat",
        nick: "CRT_FAN",
        status: "in_match",
        game: "Contra",
        room_id: roomId,
        region: "US-W",
        client_id: "wii-crt",
      },
    });
    assert.equal(hb1.status, 200);
    assert.equal(hb1.json.kind, "heartbeat");
    assert.ok(hb1.json.online_count >= 1);

    const hb2 = await api(addr.httpUrl, "POST", "/v1/lounge/heartbeat", {
      body: {
        nick: "P2_CHALLENGER",
        status: "lobby",
        region: "EU",
        client_id: "wii-eu",
      },
    });
    assert.equal(hb2.status, 200);
    assert.equal(hb2.json.nick, "P2_CHALLENGER");

    // Existing room listing & join still 100% backwards-compatible
    const roomsList = await api(addr.httpUrl, "GET", "/v1/rooms?system=snes", { token: guest.token });
    assert.equal(roomsList.status, 200);
    assert.equal(roomsList.json.rooms.length, 1);
    assert.equal(roomsList.json.rooms[0].id, roomId);

    const joinRes = await api(addr.httpUrl, "POST", "/v1/rooms/join", {
      token: guest.token,
      body: { code: roomCode, rom_sha256: romSha },
    });
    assert.equal(joinRes.status, 200);
    assert.equal(joinRes.json.room.players.length, 2);
  } finally {
    await srv.close();
  }
});

test("Scanline Lounge v1: sanitization, 120-char cap, rate limiting, flood & duplicate suppression", async () => {
  const srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath: ":memory:",
    adminKey: "test-lounge-secret",
    loungeChatMinIntervalMs: 120,
    loungeChatBurstWindowMs: 5000,
    loungeChatBurstMax: 3,
    loungeDuplicateWindowMs: 5000,
  });
  const addr = await srv.start();
  try {
    // Control chars + ANSI + Unicode punctuation sanitized to pure ASCII 0x20..0x7E
    const dirty = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: {
        channel: "lobby",
        nick: "CLEANER",
        client_id: "wii-clean",
        text: "  Hello\x00\x07 \x1b[31mCRT\x1b[0m \u2022 \u201Cretro\u201D \u2014 world!\r\n  ",
      },
    });
    assert.equal(dirty.status, 201);
    assert.equal(dirty.json.message.text, 'Hello CRT * "retro" - world!');
    assert.ok(/^[\x20-\x7E]+$/.test(dirty.json.message.text));

    // Only control chars -> 400 empty_message
    const onlyCtrl = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER2", client_id: "wii-c2", text: "\x00\x01\x02\r\n\t" },
    });
    assert.equal(onlyCtrl.status, 400);
    assert.equal(onlyCtrl.json.error, "empty_message");

    // >120 chars -> 400 message_too_long
    const tooLong = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER2", client_id: "wii-c2", text: "A".repeat(121) },
    });
    assert.equal(tooLong.status, 400);
    assert.equal(tooLong.json.error, "message_too_long");

    // Exact 120 chars -> accepted
    const exact120 = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER2", client_id: "wii-c2", text: "A".repeat(120) },
    });
    assert.equal(exact120.status, 201);
    assert.equal(exact120.json.message.text.length, 120);

    // Minimum interval rate limit (immediate second message -> 429 + Retry-After)
    const fast = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER2", client_id: "wii-c2", text: "Too fast!" },
    });
    assert.equal(fast.status, 429);
    assert.equal(fast.json.error, "rate_limited");
    assert.ok(Number(fast.headers.get("retry-after")) >= 1);

    // Wait past min interval, send duplicate -> 429 duplicate_message
    await new Promise((r) => setTimeout(r, 140));
    const dup = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER2", client_id: "wii-c2", text: "a".repeat(120) },
    });
    assert.equal(dup.status, 429);
    assert.equal(dup.json.error, "duplicate_message");

    // Burst cap (max 3 per IP/sender in 5s window: already sent 2 from this IP: dirty + exact120)
    const third = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER3", client_id: "wii-c3", text: "Third burst msg" },
    });
    assert.equal(third.status, 201);

    const fourth = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "CLEANER4", client_id: "wii-c4", text: "Fourth triggers burst" },
    });
    assert.equal(fourth.status, 429);
    assert.equal(fourth.json.error, "rate_limited");
  } finally {
    await srv.close();
  }
});

test("Scanline Lounge v1: presence staleness expiry", async () => {
  const srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath: ":memory:",
    loungePresenceTtlMs: 120,
    cleanupIntervalMs: 50,
  });
  const addr = await srv.start();
  try {
    const p1 = await api(addr.httpUrl, "POST", "/v1/lounge/heartbeat", {
      body: { nick: "ONLINE_NOW", status: "lobby", region: "US-E", client_id: "wii-ttl-1" },
    });
    assert.equal(p1.status, 200);
    assert.equal(p1.json.online_count, 1);

    const check1 = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(check1.json.online_count, 1);
    assert.equal(check1.json.online[0].nick, "ONLINE_NOW");

    await new Promise((r) => setTimeout(r, 180));

    const check2 = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(check2.json.online_count, 0);
    assert.deepEqual(check2.json.online, []);
  } finally {
    await srv.close();
  }
});

test("Scanline Lounge v1: authenticated admin commands (401/403 rejection, 200 acceptance, persistence across restart)", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "scanline-lounge-test-"));
  const dbPath = path.join(tmpDir, "lounge.db");
  const adminToken = "super-secret-lounge-admin-token-999";

  let srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath,
    adminKey: adminToken,
    loungeChatMinIntervalMs: 0,
    loungeChatBurstMax: 50,
    loungeDuplicateWindowMs: 0,
  });
  let addr = await srv.start();
  try {
    // 1. Missing token -> 401
    const noAuth = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      body: { action: "announce", text: "Unauthorized!" },
    });
    assert.equal(noAuth.status, 401);

    // 2. Wrong token -> 403
    const badAuth = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: "wrong-token",
      body: { action: "announce", text: "Forbidden!" },
    });
    assert.equal(badAuth.status, 403);

    // 3. Public /v1/chat trying /announce -> 403 admin_required
    const pubAdminTry = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "TROLL", client_id: "wii-troll", text: "/announce hacked" },
    });
    assert.equal(pubAdminTry.status, 403);
    assert.equal(pubAdminTry.json.error, "admin_required");

    // 4. Valid Bearer token -> announce sets pinned banner + broadcasts [NEWS]
    const ann = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { action: "announce", text: "SCANLINE LOUNGE LIVE \u2022 PRESS Y/R TO CHAT" },
    });
    assert.equal(ann.status, 200);
    assert.equal(ann.json.announcement, "SCANLINE LOUNGE LIVE * PRESS Y/R TO CHAT");
    assert.equal(ann.json.message.kind, "news");
    assert.equal(ann.json.message.nick, "NEWS");

    const state1 = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(state1.json.announcement, "SCANLINE LOUNGE LIVE * PRESS Y/R TO CHAT");
    assert.deepEqual(state1.json.announcements, ["SCANLINE LOUNGE LIVE * PRESS Y/R TO CHAT"]);
    assert.equal(state1.json.messages[0].kind, "news");

    // 5. Kick removes from presence and enforces cooldown
    await api(addr.httpUrl, "POST", "/v1/lounge/heartbeat", {
      body: { nick: "GRIEFER", client_id: "wii-grief", status: "lobby" },
    });
    const kickRes = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { command: "/kick GRIEFER spamming", cooldown_sec: 30 },
    });
    assert.equal(kickRes.status, 200);
    assert.equal(kickRes.json.kicked_count, 1);

    const postAfterKick = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "GRIEFER", client_id: "wii-grief", text: "let me back in" },
    });
    assert.equal(postAfterKick.status, 403);
    assert.equal(postAfterKick.json.error, "kicked");

    // 6. Ban & unban (nick + client_id)
    const banRes = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { action: "ban", nick: "BADUSER", reason: "abuse" },
    });
    assert.equal(banRes.status, 200);
    assert.equal(banRes.json.ban.kind, "nick");

    const bannedChat = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "BADUSER", client_id: "wii-bad", text: "hello" },
    });
    assert.equal(bannedChat.status, 403);
    assert.equal(bannedChat.json.error, "banned");

    const unbanRes = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { action: "unban", nick: "BADUSER" },
    });
    assert.equal(unbanRes.status, 200);
    assert.equal(unbanRes.json.removed, true);

    const afterUnban = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "BADUSER", client_id: "wii-bad", text: "reformed now" },
    });
    assert.equal(afterUnban.status, 201);

    // 7. Admin overview GET /v1/admin/lounge
    const overview = await api(addr.httpUrl, "GET", "/v1/admin/lounge", { token: adminToken });
    assert.equal(overview.status, 200);
    assert.equal(overview.json.ok, true);
    assert.ok(overview.json.next_id >= 3);

    // 8. Clear chat preserves monotonic next_id!
    const beforeClearId = overview.json.next_id;
    const clearRes = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { command: "/clear lobby" },
    });
    assert.equal(clearRes.status, 200);
    assert.ok(clearRes.json.cleared >= 1);

    const afterClear = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(afterClear.json.messages.length, 0);
    assert.equal(afterClear.json.next_id, beforeClearId);

    const newMsg = await api(addr.httpUrl, "POST", "/v1/chat", {
      body: { channel: "lobby", nick: "JOEL", client_id: "wii-joel", text: "Fresh chat after clear" },
    });
    assert.equal(newMsg.status, 201);
    assert.equal(newMsg.json.message.id, beforeClearId + 1);

    // 9. Restart server with same SQLite DB -> announcement, scrollback, and monotonic next_id persist!
    await srv.close();
    srv = createScanlineServer({
      httpPort: 0,
      udpPort: 0,
      dbPath,
      adminKey: adminToken,
    });
    addr = await srv.start();

    const afterRestart = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(afterRestart.status, 200);
    assert.equal(afterRestart.json.announcement, "SCANLINE LOUNGE LIVE * PRESS Y/R TO CHAT");
    assert.equal(afterRestart.json.messages.length, 1);
    assert.equal(afterRestart.json.messages[0].text, "Fresh chat after clear");
    assert.equal(afterRestart.json.next_id, beforeClearId + 1);

    // 10. Clear announcements
    const clearNews = await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
      token: adminToken,
      body: { command: "/clear-news" },
    });
    assert.equal(clearNews.status, 200);
    const noNews = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(noNews.json.announcement, "");
    assert.deepEqual(noNews.json.announcements, []);
  } finally {
    await srv.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Scanline Lounge v1: worst-case Wii response fits strictly inside 16KB ONLINE_RESP_MAX and pure ASCII", async () => {
  const srv = createScanlineServer({
    httpPort: 0,
    udpPort: 0,
    dbPath: ":memory:",
    adminKey: "test-lounge-secret",
    loungeChatMinIntervalMs: 0,
    loungeChatBurstMax: 200,
    loungeDuplicateWindowMs: 0,
    httpRateLimitMax: 500,
  });
  const addr = await srv.start();
  try {
    for (let i = 1; i <= 5; i++) {
      await api(addr.httpUrl, "POST", "/v1/admin/lounge", {
        token: "test-lounge-secret",
        body: { action: "announce", text: `ANNOUNCEMENT #${i} ` + "X".repeat(95), broadcast: false },
      });
    }
    for (let i = 1; i <= 40; i++) {
      await api(addr.httpUrl, "POST", "/v1/chat", {
        body: {
          channel: "lobby",
          nick: `PLAYER_${String(i).padStart(2, "0")}`,
          client_id: `wii-p${i}`,
          status: i % 2 === 0 ? "hosting" : "lobby",
          game: "Super Mario World",
          region: "US-E",
          text: `Msg ${i}: ` + "W".repeat(110),
        },
      });
    }
    const res = await api(addr.httpUrl, "GET", "/v1/lounge?channel=lobby");
    assert.equal(res.status, 200);
    assert.equal(res.json.messages.length, 40);
    assert.equal(res.json.online.length, 40);
    assert.equal(res.json.announcements.length, 5);
    assert.ok(Buffer.byteLength(res.text, "utf8") < 16384, `Payload too big for Wii: ${res.text.length} bytes`);
    assert.ok(/^[\x20-\x7E]+$/.test(res.text), "Response must be pure printable ASCII");
  } finally {
    await srv.close();
  }
});
