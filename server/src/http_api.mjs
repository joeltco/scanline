import {
  AUTH_CHALLENGE_PREFIX,
  constantTimeEqualStr,
  isHexOfBytes,
  verifyEd25519Challenge,
} from "./crypto.mjs";
import { FixedWindowRateLimiter } from "./ratelimit.mjs";

function normalizeIp(raw) {
  if (!raw || typeof raw !== "string") return "0.0.0.0";
  const first = raw.split(",")[0].trim();
  return first.startsWith("::ffff:") ? first.slice(7) : first;
}

function getClientIp(req, trustProxy) {
  if (trustProxy && req.headers["x-forwarded-for"]) {
    return normalizeIp(String(req.headers["x-forwarded-for"]));
  }
  return normalizeIp(req.socket?.remoteAddress || "0.0.0.0");
}

function sendJson(res, status, obj) {
  const payload = Buffer.from(JSON.stringify(obj), "utf8");
  res.writeHead(status, {
    "Content-Type": "application/json; charset=utf-8",
    "Content-Length": payload.length,
    "Cache-Control": "no-store",
    "X-Content-Type-Options": "nosniff",
  });
  res.end(payload);
}

function sendError(res, status, error, message, extra = null) {
  const body = extra ? { error, message, ...extra } : { error, message };
  sendJson(res, status, body);
}

async function readJsonBody(req, maxBytes) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let total = 0;
    let settled = false;

    const fail = (status, error, message) => {
      if (settled) return;
      settled = true;
      reject({ status, error, message });
    };

    req.on("data", (chunk) => {
      if (settled) return;
      total += chunk.length;
      if (total > maxBytes) {
        fail(413, "payload_too_large", `Request body exceeds ${maxBytes} bytes`);
        req.resume();
        return;
      }
      chunks.push(chunk);
    });

    req.on("end", () => {
      if (settled) return;
      settled = true;
      if (total === 0) {
        resolve({});
        return;
      }
      try {
        const parsed = JSON.parse(Buffer.concat(chunks).toString("utf8"));
        if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
          reject({ status: 400, error: "invalid_json", message: "JSON body must be an object" });
          return;
        }
        resolve(parsed);
      } catch {
        reject({ status: 400, error: "invalid_json", message: "Malformed JSON body" });
      }
    });

    req.on("error", () => {
      fail(400, "read_error", "Failed to read request body");
    });
  });
}

async function readRawBody(req, maxBytes) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let total = 0;
    let settled = false;

    const fail = (status, error, message) => {
      if (settled) return;
      settled = true;
      reject({ status, error, message });
    };

    const clHeader = req.headers["content-length"];
    if (clHeader !== undefined) {
      const declared = Number(clHeader);
      if (Number.isFinite(declared) && declared > maxBytes) {
        fail(413, "patch_too_large", `Patch exceeds maximum allowed size (${maxBytes} bytes)`);
        req.resume();
        return;
      }
    }

    req.on("data", (chunk) => {
      if (settled) return;
      total += chunk.length;
      if (total > maxBytes) {
        fail(413, "patch_too_large", `Patch exceeds maximum allowed size (${maxBytes} bytes)`);
        req.resume();
        return;
      }
      chunks.push(chunk);
    });

    req.on("end", () => {
      if (settled) return;
      settled = true;
      resolve(Buffer.concat(chunks));
    });

    req.on("error", () => {
      fail(400, "read_error", "Failed to read patch body");
    });
  });
}

function sanitizeProfile(p) {
  return {
    player_id: p.player_id,
    handle: p.handle,
    tag: p.tag,
    discriminator: p.discriminator,
    color: p.color,
    icon: p.icon,
    region: p.region,
    profile_set: p.profile_set,
  };
}

export function createHttpHandler({ config, store, lobby, relay, lounge = null }) {
  const generalLimiter = new FixedWindowRateLimiter(
    config.httpRateLimitWindowMs,
    config.httpRateLimitMax
  );
  const authLimiter = new FixedWindowRateLimiter(
    config.httpRateLimitWindowMs,
    config.authRateLimitMax
  );

  function pruneRateLimiters(now = Date.now()) {
    generalLimiter.prune(now);
    authLimiter.prune(now);
  }

  function authenticate(req, res, ip) {
    const authHeader = req.headers.authorization;
    if (!authHeader || !authHeader.startsWith("Bearer ")) {
      sendError(res, 401, "unauthorized", "Missing Bearer access token");
      return null;
    }
    const token = authHeader.slice(7).trim();
    const sess = store.getTokenSession(token);
    if (!sess) {
      sendError(res, 401, "unauthorized", "Invalid or expired access token");
      return null;
    }
    const ban = store.isBanned({ pubkey: sess.pubkey, ip });
    if (ban.banned) {
      store.revokeToken(token);
      sendError(res, 403, "banned", ban.reason || "Device or IP is banned");
      return null;
    }
    const player = store.getPlayerById(sess.playerId);
    if (!player) {
      sendError(res, 401, "unauthorized", "Player record not found");
      return null;
    }
    store.touchPresence(player.player_id);
    return { player, token };
  }

  function requireAdmin(req, res) {
    if (!config.adminKey) {
      sendError(res, 403, "admin_disabled", "Admin API is disabled (ADMIN_KEY not set)");
      return false;
    }
    const provided = req.headers["x-admin-key"];
    if (typeof provided !== "string" || !constantTimeEqualStr(provided, config.adminKey)) {
      sendError(res, 403, "forbidden", "Invalid admin key");
      return false;
    }
    return true;
  }

  function requireLoungeAdmin(req, res) {
    const expected = config.loungeAdminToken || config.adminKey;
    if (!expected) {
      sendError(res, 403, "admin_disabled", "Lounge admin API is disabled (ADMIN_KEY not set)");
      return false;
    }
    const authHeader = req.headers.authorization;
    const xAdminKey = req.headers["x-admin-key"];
    let provided = null;
    if (typeof authHeader === "string" && authHeader.startsWith("Bearer ")) {
      provided = authHeader.slice(7).trim();
    } else if (typeof xAdminKey === "string" && xAdminKey.trim()) {
      provided = xAdminKey.trim();
    }
    if (!provided) {
      sendError(res, 401, "unauthorized", "Missing Bearer admin token");
      return false;
    }
    if (!constantTimeEqualStr(provided, expected)) {
      sendError(res, 403, "forbidden", "Invalid admin token");
      return false;
    }
    return true;
  }

  function tryAuthenticateOptional(req, res, ip) {
    const authHeader = req.headers.authorization;
    if (!authHeader) {
      return { ok: true, player: null, token: null };
    }
    const auth = authenticate(req, res, ip);
    if (!auth) return { ok: false, player: null, token: null };
    return { ok: true, player: auth.player, token: auth.token };
  }

  function resolveTargetPlayer(body) {
    if (typeof body.player_id === "string" && body.player_id.trim()) {
      return store.getPlayerById(body.player_id.trim());
    }
    if (typeof body.handle === "string" && body.handle.trim()) {
      return store.getPlayerByHandle(body.handle.trim());
    }
    return null;
  }

  const handler = async (req, res) => {
    const ip = getClientIp(req, config.trustProxy);
    const url = new URL(req.url || "/", "http://localhost");
    const pathname = url.pathname.replace(/\/+$/, "") || "/";
    const method = (req.method || "GET").toUpperCase();

    // Admin routes bypass general IP ban check only if admin key is valid; still check health first.
    if (method === "GET" && (pathname === "/v1/health" || pathname === "/healthz")) {
      const lobbyStats = lobby.getStats();
      const relayStats = relay.getStats();
      return sendJson(res, 200, {
        ok: true,
        service: "scanline-online",
        version: "0.1.0",
        relay_host: config.relayPublicHost,
        relay_udp_port: relayStats.udp_port,
        active_rooms: lobbyStats.total_rooms,
        active_sessions: relayStats.active_sessions,
      });
    }

    // Lounge admin endpoint (supports Authorization: Bearer <admin_token> or X-Admin-Key)
    if (pathname === "/v1/admin/lounge") {
      if (!lounge) return sendError(res, 404, "not_found", "Lounge not enabled");
      if (!requireLoungeAdmin(req, res)) return;
      try {
        if (method === "GET") {
          return sendJson(res, 200, lounge.getAdminOverview());
        }
        if (method === "POST") {
          const body = await readJsonBody(req, config.maxHttpBodyBytes);
          const result = lounge.handleAdminAction(body);
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          return sendJson(res, result.status || 200, result.data);
        }
        return sendError(res, 405, "method_not_allowed", "Use GET or POST on /v1/admin/lounge");
      } catch (err) {
        if (err && err.status) return sendError(res, err.status, err.error, err.message);
        return sendError(res, 500, "internal_error", "Internal server error");
      }
    }

    // Admin endpoints
    if (pathname.startsWith("/v1/admin/")) {
      if (!requireAdmin(req, res)) return;
      try {
        if (method === "GET" && pathname === "/v1/admin/bans") {
          return sendJson(res, 200, { bans: store.listBans() });
        }
        if (method === "GET" && pathname === "/v1/admin/stats") {
          return sendJson(res, 200, { lobby: lobby.getStats(), relay: relay.getStats() });
        }
        if (method === "POST" && pathname === "/v1/admin/ban") {
          const body = await readJsonBody(req, config.maxHttpBodyBytes);
          let kind = null;
          let value = null;
          if (body.pubkey) {
            if (!isHexOfBytes(body.pubkey, 32)) {
              return sendError(res, 400, "invalid_pubkey", "pubkey must be 64 hex chars");
            }
            kind = "pubkey";
            value = body.pubkey.toLowerCase();
          } else if (body.ip) {
            if (typeof body.ip !== "string" || !body.ip.trim()) {
              return sendError(res, 400, "invalid_ip", "ip must be a non-empty string");
            }
            kind = "ip";
            value = normalizeIp(body.ip);
          } else {
            return sendError(res, 400, "missing_target", "pubkey or ip is required");
          }
          const expiresAt =
            body.expires_in && Number(body.expires_in) > 0
              ? Date.now() + Number(body.expires_in) * 1000
              : null;
          const ban = store.addBan({
            kind,
            value,
            reason: typeof body.reason === "string" ? body.reason.slice(0, 128) : "",
            expiresAt,
          });
          if (kind === "pubkey") {
            const p = store.getPlayerByPubkey(value);
            if (p) lobby.handlePlayerBanned(p.player_id);
          }
          return sendJson(res, 201, { ban });
        }
        if (method === "DELETE" && pathname === "/v1/admin/ban") {
          const body = await readJsonBody(req, config.maxHttpBodyBytes);
          const kind = body.pubkey ? "pubkey" : body.ip ? "ip" : null;
          const value = body.pubkey ? String(body.pubkey).toLowerCase() : body.ip ? normalizeIp(body.ip) : null;
          if (!kind || !value) {
            return sendError(res, 400, "missing_target", "pubkey or ip is required");
          }
          const removed = store.removeBan({ kind, value });
          return sendJson(res, 200, { ok: true, removed });
        }
        return sendError(res, 404, "not_found", "Unknown admin endpoint");
      } catch (err) {
        if (err && err.status) return sendError(res, err.status, err.error, err.message);
        return sendError(res, 500, "internal_error", "Internal server error");
      }
    }

    // Check IP ban before doing anything else.
    const ipBan = store.isBanned({ ip });
    if (ipBan.banned) {
      return sendError(res, 403, "banned", ipBan.reason || "IP is banned");
    }

    // HTTP rate limiting
    const isAuthRoute = pathname.startsWith("/v1/auth/");
    const rl = isAuthRoute ? authLimiter.allow(ip) : generalLimiter.allow(ip);
    if (!rl.allowed) {
      res.setHeader("Retry-After", String(Math.max(1, Math.ceil((rl.resetAt - Date.now()) / 1000))));
      return sendError(res, 429, "rate_limited", "Too many requests");
    }

    try {
      // --- Auth routes (unauthenticated) ---
      if (method === "POST" && pathname === "/v1/auth/challenge") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        if (!isHexOfBytes(body.pubkey, 32)) {
          return sendError(res, 400, "invalid_pubkey", "pubkey must be 64 hex characters (32-byte Ed25519 key)");
        }
        const pubkey = body.pubkey.toLowerCase();
        const ban = store.isBanned({ pubkey, ip });
        if (ban.banned) {
          return sendError(res, 403, "banned", ban.reason || "Device key is banned");
        }
        const { challenge, expiresAt } = store.issueChallenge(pubkey, config.challengeTtlMs);
        return sendJson(res, 200, {
          challenge,
          prefix: AUTH_CHALLENGE_PREFIX,
          expires_in: Math.max(1, Math.ceil((expiresAt - Date.now()) / 1000)),
        });
      }

      if (method === "POST" && pathname === "/v1/auth/verify") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const { pubkey, challenge, signature } = body;
        if (!isHexOfBytes(pubkey, 32) || typeof challenge !== "string" || !isHexOfBytes(signature, 64)) {
          return sendError(
            res,
            400,
            "invalid_auth_payload",
            "pubkey (64 hex), challenge, and signature (128 hex) are required"
          );
        }
        const normPub = pubkey.toLowerCase();
        const ban = store.isBanned({ pubkey: normPub, ip });
        if (ban.banned) {
          return sendError(res, 403, "banned", ban.reason || "Device key is banned");
        }
        if (!store.consumeChallenge(normPub, challenge)) {
          return sendError(res, 401, "invalid_challenge", "Challenge expired, unknown, or already used");
        }
        if (!verifyEd25519Challenge(normPub, challenge, signature)) {
          return sendError(res, 401, "invalid_signature", "Ed25519 signature verification failed");
        }
        const { player, created } = store.getOrCreatePlayerByPubkey(normPub);
        const { token, expiresAt } = store.issueToken(player, config.tokenTtlMs);
        return sendJson(res, 200, {
          access_token: token,
          expires_in: Math.max(1, Math.ceil((expiresAt - Date.now()) / 1000)),
          created,
          profile: sanitizeProfile(player),
        });
      }

      // --- Scanline Lounge v1 routes (work with optional Bearer token or client_id + nick) ---
      if (lounge && method === "GET" && pathname === "/v1/lounge") {
        const optAuth = tryAuthenticateOptional(req, res, ip);
        if (!optAuth.ok) return;
        const result = lounge.getLoungeState({
          channel: url.searchParams.get("channel") || "lobby",
          since: url.searchParams.get("since") || "0",
          player: optAuth.player,
          clientId: url.searchParams.get("client_id") || "",
          ip,
          nick: url.searchParams.get("nick") || "",
          status: url.searchParams.get("status") || "",
          game: url.searchParams.get("game") || "",
          roomId: url.searchParams.get("room_id") || "",
          region: url.searchParams.get("region") || "",
        });
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 200, result.data);
      }

      if (lounge && method === "POST" && pathname === "/v1/lounge/heartbeat") {
        const optAuth = tryAuthenticateOptional(req, res, ip);
        if (!optAuth.ok) return;
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = lounge.heartbeat({
          player: optAuth.player,
          clientId: body.client_id || "",
          ip,
          nick: body.nick || "",
          status: body.status || "",
          game: body.game || "",
          roomId: body.room_id || "",
          region: body.region || "",
        });
        if (!result.ok) {
          if (result.retryAfterSec) res.setHeader("Retry-After", String(result.retryAfterSec));
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 200, result.data);
      }

      if (lounge && method === "POST" && pathname === "/v1/chat") {
        const optAuth = tryAuthenticateOptional(req, res, ip);
        if (!optAuth.ok) return;
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = lounge.postChat({
          channel: body.channel || "lobby",
          nick: body.nick || "",
          kind: body.kind || "chat",
          text: body.text || "",
          room_id: body.room_id || "",
          client_id: body.client_id || "",
          status: body.status || "",
          game: body.game || "",
          region: body.region || "",
          player: optAuth.player,
          ip,
        });
        if (!result.ok) {
          if (result.retryAfterSec) res.setHeader("Retry-After", String(result.retryAfterSec));
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, result.status || 200, result.data);
      }

      // --- Authenticated routes ---
      const auth = authenticate(req, res, ip);
      if (!auth) return;
      const { player, token } = auth;

      if (method === "POST" && pathname === "/v1/auth/logout") {
        store.revokeToken(token);
        return sendJson(res, 200, { ok: true });
      }

      if (method === "POST" && pathname === "/v1/presence/heartbeat") {
        return sendJson(res, 200, { ok: true, server_time: Date.now() });
      }

      // Profile
      if (method === "GET" && pathname === "/v1/profile") {
        return sendJson(res, 200, { profile: sanitizeProfile(player) });
      }

      if (method === "PUT" && pathname === "/v1/profile") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = store.updateProfile(player.player_id, body);
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 200, { profile: sanitizeProfile(result.profile) });
      }

      // Friends
      if (method === "GET" && pathname === "/v1/friends") {
        const now = Date.now();
        const friends = store.listFriends(player.player_id).map((f) => {
          const activity = lobby.getPlayerActivity(f.player_id);
          const online = now - f.last_seen_at <= config.presenceOnlineMs;
          const status = activity ? activity.state : online ? "online" : "offline";
          return {
            player_id: f.player_id,
            handle: f.handle,
            tag: f.tag,
            discriminator: f.discriminator,
            color: f.color,
            icon: f.icon,
            region: f.region,
            status,
            room_id: activity ? activity.room_id : null,
            room_code: activity ? activity.room_code : null,
            title: activity ? activity.title : null,
          };
        });
        return sendJson(res, 200, { friends });
      }

      if (method === "POST" && pathname === "/v1/friends") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const target = resolveTargetPlayer(body);
        if (!target) {
          return sendError(res, 404, "player_not_found", "Target player not found");
        }
        const resAdd = store.addFriend(player.player_id, target.player_id);
        if (!resAdd.ok) {
          return sendError(res, resAdd.status, resAdd.error, resAdd.message);
        }
        return sendJson(res, 201, { friend: sanitizeProfile(resAdd.friend) });
      }

      let match = /^\/v1\/friends\/([0-9a-fA-F]{16})$/.exec(pathname);
      if (method === "DELETE" && match) {
        const removed = store.removeFriend(player.player_id, match[1].toLowerCase());
        return sendJson(res, 200, { ok: true, removed });
      }

      // Blocks
      if (method === "GET" && pathname === "/v1/blocks") {
        return sendJson(res, 200, { blocks: store.listBlocks(player.player_id) });
      }

      if (method === "POST" && pathname === "/v1/blocks") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const target = resolveTargetPlayer(body);
        if (!target) {
          return sendError(res, 404, "player_not_found", "Target player not found");
        }
        const resBlock = store.addBlock(player.player_id, target.player_id);
        if (!resBlock.ok) {
          return sendError(res, resBlock.status, resBlock.error, resBlock.message);
        }
        lobby.handleBlockCreated(player.player_id, target.player_id);
        return sendJson(res, 201, { blocked: sanitizeProfile(resBlock.blocked) });
      }

      match = /^\/v1\/blocks\/([0-9a-fA-F]{16})$/.exec(pathname);
      if (method === "DELETE" && match) {
        const removed = store.removeBlock(player.player_id, match[1].toLowerCase());
        return sendJson(res, 200, { ok: true, removed });
      }

      // Rooms
      if (method === "POST" && pathname === "/v1/rooms") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = lobby.createRoom(player, body);
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 201, { room: result.room });
      }

      if (method === "GET" && pathname === "/v1/rooms") {
        const rooms = lobby.listPublicRooms(player.player_id, {
          system: url.searchParams.get("system"),
          engine: url.searchParams.get("engine"),
          orientation: url.searchParams.get("orientation"),
          rom_sha256: url.searchParams.get("rom_sha256"),
          base_rom_sha256: url.searchParams.get("base_rom_sha256"),
          filter: url.searchParams.get("filter"),
          region: url.searchParams.get("region"),
          limit: url.searchParams.get("limit"),
        });
        return sendJson(res, 200, { rooms });
      }

      if (method === "POST" && pathname === "/v1/rooms/join") {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = lobby.joinRoom(player, {
          roomId: body.room_id ?? null,
          code: body.code ?? null,
          romSha256: body.rom_sha256 ?? null,
          baseRomSha256: body.base_rom_sha256 ?? null,
          biosSha256: body.bios_sha256 ?? null,
        });
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message, result.extra);
        }
        return sendJson(res, 200, { room: result.room });
      }

      // Ephemeral in-memory Host->Guest patch relay (strictly <= 256 KB, validated IPS/BPS, never persisted)
      match = /^\/v1\/rooms\/([A-Za-z0-9_-]{4,32})\/patch$/.exec(pathname);
      if (match) {
        const idOrCode = match[1];
        if (method === "PUT") {
          const rawBuf = await readRawBody(req, config.maxPatchBytes);
          const result = lobby.uploadRoomPatch(player, idOrCode, rawBuf);
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          return sendJson(res, 200, { room: result.room });
        }
        if (method === "GET") {
          const result = lobby.getRoomPatch(player, idOrCode);
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          res.writeHead(200, {
            "Content-Type": "application/octet-stream",
            "Content-Length": result.buffer.length,
            "Cache-Control": "no-store",
            "X-Content-Type-Options": "nosniff",
            "X-Patch-Format": result.patch.format,
            "X-Patch-SHA256": result.patch.sha256,
            "X-Patch-Name": result.patch.name,
          });
          res.end(result.buffer);
          return;
        }
      }

      match = /^\/v1\/rooms\/([A-Za-z0-9_-]{4,32})\/patch\/confirm$/.exec(pathname);
      if (method === "POST" && match) {
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        const result = lobby.confirmGuestPatch(player, match[1], body.rom_sha256 ?? null);
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 200, { room: result.room });
      }

      match = /^\/v1\/rooms\/([A-Za-z0-9_-]{4,32})$/.exec(pathname);
      if (method === "GET" && match) {
        const result = lobby.getRoom(match[1], player.player_id);
        if (!result.ok) {
          return sendError(res, result.status, result.error, result.message);
        }
        return sendJson(res, 200, { room: result.room });
      }

      match = /^\/v1\/rooms\/([A-Za-z0-9_-]{4,32})\/(join|ready|kick|leave)$/.exec(pathname);
      if (method === "POST" && match) {
        const [, idOrCode, action] = match;
        const body = await readJsonBody(req, config.maxHttpBodyBytes);
        if (action === "join") {
          const result = lobby.joinRoom(player, {
            roomId: idOrCode,
            romSha256: body.rom_sha256 ?? null,
            baseRomSha256: body.base_rom_sha256 ?? null,
            biosSha256: body.bios_sha256 ?? null,
          });
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message, result.extra);
          }
          return sendJson(res, 200, { room: result.room });
        }
        if (action === "ready") {
          const result = lobby.setReady(
            player,
            idOrCode,
            typeof body.ready === "boolean" ? body.ready : null,
            body.rom_sha256 ?? null
          );
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          return sendJson(res, 200, { room: result.room });
        }
        if (action === "kick") {
          const result = lobby.kickPlayer(player, idOrCode, {
            playerId: body.player_id ?? null,
            slot: body.slot ?? null,
          });
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          return sendJson(res, 200, {
            kicked_player_id: result.kicked_player_id,
            room: result.room,
          });
        }
        if (action === "leave") {
          const result = lobby.leaveRoom(player, idOrCode);
          if (!result.ok) {
            return sendError(res, result.status, result.error, result.message);
          }
          return sendJson(res, 200, result);
        }
      }

      return sendError(res, 404, "not_found", "Unknown endpoint");
    } catch (err) {
      if (err && err.status) {
        return sendError(res, err.status, err.error, err.message);
      }
      return sendError(res, 500, "internal_error", "Internal server error");
    }
  };

  handler.pruneRateLimiters = pruneRateLimiters;
  return handler;
}
