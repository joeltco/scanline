// Scanline Lounge v1 — Chat, Pinned Announcements, Presence Roster, and Room Feed.
// Compact, pure-ASCII (0x20..0x7E) JSON responses designed for Wii BearSSL + zero-malloc C parsing.

import { REGIONS } from "./config.mjs";
import { checkProfanity } from "./profanity.mjs";

const ALLOWED_STATUSES = new Set(["lobby", "hosting", "in_match"]);
const ALLOWED_KINDS = new Set(["chat", "news", "room", "invite", "action", "sys"]);

/**
 * Normalize common Unicode punctuation to ASCII equivalents, strip all control chars
 * and non-ASCII bytes outside 0x20..0x7E, collapse whitespace, and trim.
 */
export function sanitizeAsciiText(raw) {
  if (typeof raw !== "string") return "";
  const mapped = raw
    .replace(/\x1b\[[0-9;?]*[A-Za-z]/g, "")
    .replace(/[\u2022\u00B7]/g, "*")
    .replace(/[\u2013\u2014]/g, "-")
    .replace(/[\u2018\u2019]/g, "'")
    .replace(/[\u201C\u201D]/g, '"');
  let out = "";
  for (let i = 0; i < mapped.length; i++) {
    const code = mapped.charCodeAt(i);
    if (code >= 0x20 && code <= 0x7e) {
      out += mapped[i];
    } else if (code === 0x09 || code === 0x0a || code === 0x0d) {
      out += " ";
    }
  }
  return out.replace(/\s+/g, " ").trim();
}

export function sanitizeShortField(raw, maxLen = 48) {
  const clean = sanitizeAsciiText(raw);
  return clean.length > maxLen ? clean.slice(0, maxLen).trim() : clean;
}

export function validateLoungeNick(rawNick) {
  if (typeof rawNick !== "string") {
    return { ok: false, error: "invalid_nick", message: "nick must be a string" };
  }
  const clean = sanitizeAsciiText(rawNick);
  if (clean.length < 2 || clean.length > 16) {
    return { ok: false, error: "invalid_nick", message: "nick must be 2-16 characters" };
  }
  if (!/^[A-Za-z0-9_#.\-]{2,16}$/.test(clean)) {
    return {
      ok: false,
      error: "invalid_nick",
      message: "nick may only use A-Z, 0-9, _, -, ., #",
    };
  }
  if (!/[A-Za-z0-9]/.test(clean)) {
    return { ok: false, error: "invalid_nick", message: "nick must contain a letter or digit" };
  }
  const baseForReserved = clean.replace(/#\d{1,4}$/, "");
  const prof = checkProfanity(baseForReserved || clean, { checkReserved: true });
  if (!prof.ok) {
    return {
      ok: false,
      error: prof.reason === "reserved_tag" ? "reserved_nick" : "profanity_rejected",
      message:
        prof.reason === "reserved_tag"
          ? "nick is reserved"
          : "nick contains disallowed language",
    };
  }
  return { ok: true, nick: clean };
}

export function normalizeStatus(rawStatus) {
  if (typeof rawStatus !== "string" || !rawStatus.trim()) return "lobby";
  const s = rawStatus.trim().toLowerCase();
  if (ALLOWED_STATUSES.has(s)) return s;
  if (s === "in_game" || s === "playing" || s === "launching") return "in_match";
  if (s === "host" || s === "waiting") return "hosting";
  return "lobby";
}

export function normalizeRegion(rawRegion) {
  if (typeof rawRegion !== "string" || !rawRegion.trim()) return "";
  const up = rawRegion.trim().toUpperCase();
  return REGIONS.includes(up) ? up : "";
}

export function sanitizeClientId(rawClientId) {
  if (typeof rawClientId !== "string") return "";
  const clean = sanitizeAsciiText(rawClientId).replace(/[^A-Za-z0-9_.:-]/g, "");
  return clean.slice(0, 48);
}

export class LoungeManager {
  constructor({ config, store, lobby }) {
    this.config = config;
    this.store = store;
    this.lobby = lobby;

    this.lastId = store.getLoungeLastId();
    this.lobbyMessages = store.loadLoungeLobbyMessages(config.loungeMaxScrollback);
    this.roomChannels = new Map(); // channelKey ("room:<id>") -> { messages: [], updatedAt }
    this.announcements = store.listLoungeAnnouncements().map((a) => a.text);

    // Live presence roster: key -> { key, clientId, playerId, ip, nick, status, game, room_id, region, lastSeenAt }
    this.presence = new Map();

    // Anti-spam / flood / kick trackers
    this.lastChatAt = new Map(); // senderKey -> ms
    this.chatBurstTimestamps = new Map(); // senderKey -> number[]
    this.lastChatText = new Map(); // senderKey -> { norm, at }
    this.kickCooldowns = new Map(); // targetKey -> expiresAt
    this.nickBySenderKey = new Map(); // senderKey -> current nick (after /nick)
  }

  _nextId() {
    this.lastId += 1;
    this.store.setLoungeLastId(this.lastId);
    return this.lastId;
  }

  normalizeChannel(rawChannel) {
    if (rawChannel === undefined || rawChannel === null || rawChannel === "") {
      return { ok: true, channel: "lobby" };
    }
    if (typeof rawChannel !== "string") {
      return { ok: false, error: "invalid_channel", message: "channel must be a string" };
    }
    let ch = sanitizeAsciiText(rawChannel);
    if (ch.startsWith("#")) ch = ch.slice(1);
    if (!ch || ch.toLowerCase() === "lobby") {
      return { ok: true, channel: "lobby" };
    }
    const m = /^room:([A-Za-z0-9_-]{2,32})$/i.exec(ch);
    if (!m) {
      return {
        ok: false,
        error: "invalid_channel",
        message: "channel must be 'lobby' or 'room:<room_id>'",
      };
    }
    let roomId = m[1];
    if (this.lobby && typeof this.lobby.getRoomMeta === "function") {
      const meta = this.lobby.getRoomMeta(roomId);
      if (meta) roomId = meta.id;
    }
    return { ok: true, channel: `room:${roomId}` };
  }

  _appendMessage(channel, { kind, nick, text, room_id = "", system = "", title = "", now = Date.now() }) {
    const safeKind = ALLOWED_KINDS.has(kind) ? kind : "chat";
    const msg = {
      id: this._nextId(),
      ts: Math.floor(now / 1000),
      kind: safeKind,
      nick: sanitizeShortField(nick || "SYSTEM", 20),
      text: sanitizeShortField(text || "", this.config.loungeMaxMessageLen),
      room_id: sanitizeShortField(room_id || "", 32),
      system: sanitizeShortField(system || "", 16).toLowerCase(),
      title: sanitizeShortField(title || "", 48),
    };

    if (channel === "lobby") {
      this.lobbyMessages.push(msg);
      if (this.lobbyMessages.length > this.config.loungeMaxScrollback) {
        this.lobbyMessages.splice(0, this.lobbyMessages.length - this.config.loungeMaxScrollback);
      }
      this.store.saveLoungeLobbyMessage(msg, this.config.loungeMaxScrollback);
    } else {
      let bucket = this.roomChannels.get(channel);
      if (!bucket) {
        bucket = { messages: [], updatedAt: now };
        this.roomChannels.set(channel, bucket);
      }
      bucket.messages.push(msg);
      if (bucket.messages.length > this.config.loungeMaxScrollback) {
        bucket.messages.splice(0, bucket.messages.length - this.config.loungeMaxScrollback);
      }
      bucket.updatedAt = now;
    }

    return msg;
  }

  _getChannelMessages(channel) {
    if (channel === "lobby") return this.lobbyMessages;
    const bucket = this.roomChannels.get(channel);
    return bucket ? bucket.messages : [];
  }

  _senderKey({ player = null, clientId = "", ip = "0.0.0.0", nick = "" }) {
    if (player && player.player_id) return `p:${player.player_id}`;
    if (clientId) return `c:${clientId.toLowerCase()}`;
    return `ip:${ip}:${nick.toLowerCase()}`;
  }

  _isKicked({ player = null, clientId = "", nick = "" }, now = Date.now()) {
    const keys = [];
    if (player && player.player_id) keys.push(`p:${player.player_id}`);
    if (clientId) keys.push(`c:${clientId.toLowerCase()}`);
    if (nick) keys.push(`n:${nick.toLowerCase()}`);
    for (const k of keys) {
      const exp = this.kickCooldowns.get(k);
      if (exp) {
        if (exp > now) return { kicked: true, retryAfterMs: exp - now };
        this.kickCooldowns.delete(k);
      }
    }
    return { kicked: false };
  }

  _checkRestrictions({ player = null, clientId = "", ip = "0.0.0.0", nick = "" }, now = Date.now()) {
    const kick = this._isKicked({ player, clientId, nick }, now);
    if (kick.kicked) {
      return {
        ok: false,
        status: 403,
        error: "kicked",
        message: "You were temporarily kicked from Scanline Lounge",
        retryAfterSec: Math.max(1, Math.ceil(kick.retryAfterMs / 1000)),
      };
    }
    const ban = this.store.checkLoungeBan(
      {
        nick,
        clientId,
        ip,
        pubkey: player ? player.pubkey : null,
      },
      now
    );
    if (ban.restricted) {
      return {
        ok: false,
        status: 403,
        error: ban.mode === "mute" ? "muted" : "banned",
        message: ban.reason || (ban.mode === "mute" ? "You are muted in Lounge" : "You are banned from Lounge"),
      };
    }
    return { ok: true };
  }

  touchPresence(
    {
      player = null,
      clientId = "",
      ip = "0.0.0.0",
      nick = "",
      status = "",
      game = "",
      roomId = "",
      region = "",
    },
    now = Date.now()
  ) {
    const cleanClientId = sanitizeClientId(clientId);
    const key = this._senderKey({ player, clientId: cleanClientId, ip, nick: sanitizeAsciiText(nick) });
    const prev = this.presence.get(key);

    // Resolve nick cleanly (explicit -> previous /nick -> authenticated player tag -> empty).
    let resolvedNick = "";
    if (nick) {
      const check = validateLoungeNick(nick);
      if (check.ok) {
        resolvedNick = check.nick;
      }
    }
    if (!resolvedNick && this.nickBySenderKey.has(key)) {
      resolvedNick = this.nickBySenderKey.get(key);
    }
    if (!resolvedNick && player && player.tag) {
      resolvedNick = player.tag;
    }
    if (!resolvedNick && prev && prev.nick) {
      resolvedNick = prev.nick;
    }
    if (!resolvedNick) return null;

    // Don't list kicked or banned users in online roster.
    const restrict = this._checkRestrictions(
      { player, clientId: cleanClientId, ip, nick: resolvedNick },
      now
    );
    if (!restrict.ok) return null;

    // Derive activity from LobbyManager if authenticated player is in a room and caller didn't specify.
    let resolvedStatus = status ? normalizeStatus(status) : prev ? prev.status : "lobby";
    let resolvedGame = game !== undefined && game !== "" ? sanitizeShortField(game, 48) : prev ? prev.game : "";
    let resolvedRoomId =
      roomId !== undefined && roomId !== "" ? sanitizeShortField(roomId, 32) : prev ? prev.room_id : "";
    let resolvedRegion =
      normalizeRegion(region) || (player ? player.region : "") || (prev ? prev.region : "");

    if (player && this.lobby && typeof this.lobby.getPlayerActivity === "function") {
      const act = this.lobby.getPlayerActivity(player.player_id);
      if (act) {
        if (!status) resolvedStatus = act.state === "in_game" ? "in_match" : "hosting";
        if (!game && act.title) resolvedGame = sanitizeShortField(act.title, 48);
        if (!roomId && act.room_id) resolvedRoomId = sanitizeShortField(act.room_id, 32);
      } else if (!status) {
        resolvedStatus = "lobby";
        if (!roomId) resolvedRoomId = "";
      }
    }

    const entry = {
      key,
      clientId: cleanClientId,
      playerId: player ? player.player_id : "",
      ip,
      nick: resolvedNick,
      status: resolvedStatus,
      game: resolvedGame,
      room_id: resolvedRoomId,
      region: resolvedRegion,
      lastSeenAt: now,
    };
    this.presence.set(key, entry);
    this.nickBySenderKey.set(key, resolvedNick);
    return entry;
  }

  getOnlineList(now = Date.now()) {
    this.prunePresence(now);
    const all = [...this.presence.values()];
    const rank = { hosting: 0, in_match: 1, lobby: 2 };
    all.sort((a, b) => {
      const ra = rank[a.status] ?? 2;
      const rb = rank[b.status] ?? 2;
      if (ra !== rb) return ra - rb;
      return a.nick.localeCompare(b.nick);
    });
    const list = all.slice(0, this.config.loungeMaxOnlineList).map((e) => ({
      nick: e.nick,
      status: e.status,
      game: e.game,
      room_id: e.room_id,
      region: e.region,
    }));
    return { online: list, online_count: all.length };
  }

  getLoungeState(
    {
      channel = "lobby",
      since = 0,
      player = null,
      clientId = "",
      ip = "0.0.0.0",
      nick = "",
      status = "",
      game = "",
      roomId = "",
      region = "",
    },
    now = Date.now()
  ) {
    const chanCheck = this.normalizeChannel(channel);
    if (!chanCheck.ok) {
      return { ok: false, status: 400, error: chanCheck.error, message: chanCheck.message };
    }

    const sinceNum = Number(since);
    const sinceId = Number.isInteger(sinceNum) && sinceNum > 0 ? sinceNum : 0;

    if (nick || player) {
      this.touchPresence({ player, clientId, ip, nick, status, game, roomId, region }, now);
    }

    const rawMsgs = this._getChannelMessages(chanCheck.channel);
    const filtered = sinceId > 0 ? rawMsgs.filter((m) => m.id > sinceId) : rawMsgs.slice();
    const messages = filtered.slice(-this.config.loungeMaxScrollback);

    const { online, online_count } = this.getOnlineList(now);
    const announcements = this.announcements.slice();
    const announcement = announcements.length > 0 ? announcements[announcements.length - 1] : "";

    return {
      ok: true,
      data: {
        ok: true,
        channel: chanCheck.channel,
        announcement,
        announcements,
        next_id: this.lastId,
        messages,
        online,
        online_count,
      },
    };
  }

  heartbeat(
    { player = null, clientId = "", ip = "0.0.0.0", nick = "", status = "", game = "", roomId = "", region = "" },
    now = Date.now()
  ) {
    if (!nick && !player) {
      return { ok: false, status: 400, error: "missing_nick", message: "nick is required for heartbeat" };
    }
    if (nick) {
      const check = validateLoungeNick(nick);
      if (!check.ok) {
        return { ok: false, status: 400, error: check.error, message: check.message };
      }
    }
    const cleanClientId = sanitizeClientId(clientId);
    const restrict = this._checkRestrictions(
      { player, clientId: cleanClientId, ip, nick: sanitizeAsciiText(nick) },
      now
    );
    if (!restrict.ok) return restrict;

    const entry = this.touchPresence(
      { player, clientId: cleanClientId, ip, nick, status, game, roomId, region },
      now
    );
    const { online_count } = this.getOnlineList(now);
    return {
      ok: true,
      data: {
        ok: true,
        kind: "heartbeat",
        nick: entry ? entry.nick : "",
        server_time: Math.floor(now / 1000),
        online_count,
      },
    };
  }

  _checkChatRateLimit(senderKey, ip, textForDedup, now = Date.now()) {
    // 1. Per-sender minimum interval (default 1 msg / 2s)
    const minInterval = this.config.loungeChatMinIntervalMs;
    const prevAt = this.lastChatAt.get(senderKey) || 0;
    if (minInterval > 0 && now - prevAt < minInterval) {
      return {
        ok: false,
        status: 429,
        error: "rate_limited",
        message: "Slow down! Wait before sending another message",
        retryAfterSec: Math.max(1, Math.ceil((minInterval - (now - prevAt)) / 1000)),
      };
    }

    // 2. Burst window protection (per sender + per IP)
    const burstWin = this.config.loungeChatBurstWindowMs;
    const burstMax = this.config.loungeChatBurstMax;
    for (const key of [senderKey, `ip:${ip}`]) {
      const list = (this.chatBurstTimestamps.get(key) || []).filter((t) => now - t < burstWin);
      if (list.length >= burstMax) {
        const oldest = list[0];
        this.chatBurstTimestamps.set(key, list);
        return {
          ok: false,
          status: 429,
          error: "rate_limited",
          message: "Flood protection triggered; please wait a few seconds",
          retryAfterSec: Math.max(1, Math.ceil((burstWin - (now - oldest)) / 1000)),
        };
      }
      this.chatBurstTimestamps.set(key, list);
    }

    // 3. Duplicate message suppression
    const dupWin = this.config.loungeDuplicateWindowMs;
    const norm = textForDedup.toLowerCase();
    const lastText = this.lastChatText.get(senderKey);
    if (dupWin > 0 && norm && lastText && lastText.norm === norm && now - lastText.at < dupWin) {
      return {
        ok: false,
        status: 429,
        error: "duplicate_message",
        message: "Duplicate message suppressed",
        retryAfterSec: Math.max(1, Math.ceil((dupWin - (now - lastText.at)) / 1000)),
      };
    }

    return { ok: true };
  }

  _recordChatSent(senderKey, ip, textForDedup, now = Date.now()) {
    this.lastChatAt.set(senderKey, now);
    for (const key of [senderKey, `ip:${ip}`]) {
      const list = (this.chatBurstTimestamps.get(key) || []).filter(
        (t) => now - t < this.config.loungeChatBurstWindowMs
      );
      list.push(now);
      this.chatBurstTimestamps.set(key, list);
    }
    if (textForDedup) {
      this.lastChatText.set(senderKey, { norm: textForDedup.toLowerCase(), at: now });
    }
  }

  postChat(
    {
      channel = "lobby",
      nick = "",
      kind = "chat",
      text = "",
      room_id = "",
      client_id = "",
      status = "",
      game = "",
      region = "",
      player = null,
      ip = "0.0.0.0",
    },
    now = Date.now()
  ) {
    const reqKind = typeof kind === "string" && kind.trim() ? kind.trim().toLowerCase() : "chat";

    // Heartbeat via POST /v1/chat { kind: "heartbeat" }
    if (reqKind === "heartbeat") {
      return this.heartbeat(
        { player, clientId: client_id, ip, nick, status, game, roomId: room_id, region },
        now
      );
    }

    const chanCheck = this.normalizeChannel(channel);
    if (!chanCheck.ok) {
      return { ok: false, status: 400, error: chanCheck.error, message: chanCheck.message };
    }

    const cleanClientId = sanitizeClientId(client_id);
    const baseSenderKey = this._senderKey({
      player,
      clientId: cleanClientId,
      ip,
      nick: sanitizeAsciiText(nick),
    });

    // Resolve and validate sender nick
    let senderNick = "";
    if (nick) {
      const nickCheck = validateLoungeNick(nick);
      if (!nickCheck.ok) {
        return { ok: false, status: 400, error: nickCheck.error, message: nickCheck.message };
      }
      senderNick = nickCheck.nick;
    } else if (this.nickBySenderKey.has(baseSenderKey)) {
      senderNick = this.nickBySenderKey.get(baseSenderKey);
    } else if (player && player.tag) {
      senderNick = player.tag;
    } else {
      return { ok: false, status: 400, error: "invalid_nick", message: "nick is required (2-16 chars)" };
    }

    const senderKey = this._senderKey({ player, clientId: cleanClientId, ip, nick: senderNick });

    // Check kick / mute / ban restrictions
    const restrict = this._checkRestrictions(
      { player, clientId: cleanClientId, ip, nick: senderNick },
      now
    );
    if (!restrict.ok) return restrict;

    const cleanText = sanitizeAsciiText(typeof text === "string" ? text : "");
    if (cleanText.length > this.config.loungeMaxMessageLen) {
      return {
        ok: false,
        status: 400,
        error: "message_too_long",
        message: `Message exceeds ${this.config.loungeMaxMessageLen} character cap`,
      };
    }

    // Parse slash commands if text begins with '/'
    let effectiveKind = reqKind;
    let payloadText = cleanText;
    let explicitRoomRef = sanitizeShortField(room_id || "", 32);

    if (cleanText.startsWith("/")) {
      const sp = cleanText.indexOf(" ");
      const cmd = (sp >= 0 ? cleanText.slice(0, sp) : cleanText).toLowerCase();
      const arg = sp >= 0 ? cleanText.slice(sp + 1).trim() : "";

      if (cmd === "/me") {
        effectiveKind = "action";
        payloadText = arg;
      } else if (cmd === "/invite") {
        effectiveKind = "invite";
        payloadText = arg;
      } else if (cmd === "/nick") {
        effectiveKind = "nick";
        payloadText = arg;
      } else if (
        cmd === "/announce" ||
        cmd === "/clear-news" ||
        cmd === "/kick" ||
        cmd === "/ban" ||
        cmd === "/unban" ||
        cmd === "/clear"
      ) {
        return {
          ok: false,
          status: 403,
          error: "admin_required",
          message: "Admin commands must be sent to POST /v1/admin/lounge with a valid admin token",
        };
      } else {
        return {
          ok: false,
          status: 400,
          error: "unknown_command",
          message: "Supported commands: /me, /invite, /nick",
        };
      }
    }

    // Handle /nick command
    if (effectiveKind === "nick") {
      const nextNickCheck = validateLoungeNick(payloadText);
      if (!nextNickCheck.ok) {
        return { ok: false, status: 400, error: nextNickCheck.error, message: nextNickCheck.message };
      }
      const nextNick = nextNickCheck.nick;
      // Ensure target nick isn't banned
      const nickBan = this._checkRestrictions(
        { player, clientId: cleanClientId, ip, nick: nextNick },
        now
      );
      if (!nickBan.ok) return nickBan;

      const rl = this._checkChatRateLimit(senderKey, ip, `/nick ${nextNick}`, now);
      if (!rl.ok) return rl;

      const oldNick = this.nickBySenderKey.get(senderKey) || senderNick;
      // Remove stale IP-nick presence entry if client didn't supply client_id/player
      if (!player && !cleanClientId && oldNick.toLowerCase() !== nextNick.toLowerCase()) {
        this.presence.delete(`ip:${ip}:${oldNick.toLowerCase()}`);
      }
      const newKey = this._senderKey({ player, clientId: cleanClientId, ip, nick: nextNick });
      this.nickBySenderKey.set(senderKey, nextNick);
      this.nickBySenderKey.set(newKey, nextNick);
      this.touchPresence(
        { player, clientId: cleanClientId, ip, nick: nextNick, status, game, roomId: explicitRoomRef, region },
        now
      );

      this._recordChatSent(senderKey, ip, `/nick ${nextNick}`, now);
      const noticeText =
        oldNick.toLowerCase() === nextNick.toLowerCase()
          ? `${nextNick} confirmed nickname`
          : `${oldNick} is now ${nextNick}`;
      const msg = this._appendMessage(chanCheck.channel, {
        kind: "sys",
        nick: "SYSTEM",
        text: noticeText,
        now,
      });
      return {
        ok: true,
        status: 201,
        data: { ok: true, nick: nextNick, message: msg, next_id: this.lastId },
      };
    }

    // Handle /invite room card
    if (effectiveKind === "invite") {
      let roomMeta = null;
      let note = payloadText;

      if (explicitRoomRef && this.lobby && typeof this.lobby.getRoomMeta === "function") {
        roomMeta = this.lobby.getRoomMeta(explicitRoomRef);
      }
      if (!roomMeta && payloadText && this.lobby && typeof this.lobby.getRoomMeta === "function") {
        const firstTok = payloadText.split(" ")[0];
        const candidate = this.lobby.getRoomMeta(firstTok);
        if (candidate) {
          roomMeta = candidate;
          note = payloadText.slice(firstTok.length).trim();
        }
      }
      if (!roomMeta && player && this.lobby && typeof this.lobby.getPlayerActivity === "function") {
        const act = this.lobby.getPlayerActivity(player.player_id);
        if (act && act.room_id) {
          roomMeta = this.lobby.getRoomMeta(act.room_id);
        }
      }
      if (!roomMeta) {
        const pres = this.presence.get(senderKey);
        if (pres && pres.room_id && this.lobby && typeof this.lobby.getRoomMeta === "function") {
          roomMeta = this.lobby.getRoomMeta(pres.room_id);
        }
      }

      if (!roomMeta) {
        return {
          ok: false,
          status: 404,
          error: "room_not_found",
          message: "No active room found for /invite",
        };
      }

      if (note) {
        const prof = checkProfanity(note, { checkReserved: false });
        if (!prof.ok) {
          return { ok: false, status: 400, error: "profanity_rejected", message: "Message contains disallowed language" };
        }
      }

      const inviteText = note
        ? sanitizeShortField(`${note} [${roomMeta.code}]`, this.config.loungeMaxMessageLen)
        : sanitizeShortField(
            `INVITE: ${roomMeta.system.toUpperCase()} - ${roomMeta.title} [${roomMeta.code}]`,
            this.config.loungeMaxMessageLen
          );

      const rl = this._checkChatRateLimit(senderKey, ip, `invite:${roomMeta.id}:${inviteText}`, now);
      if (!rl.ok) return rl;

      this.touchPresence(
        {
          player,
          clientId: cleanClientId,
          ip,
          nick: senderNick,
          status: status || "hosting",
          game: game || roomMeta.title,
          roomId: roomMeta.id,
          region,
        },
        now
      );

      this._recordChatSent(senderKey, ip, `invite:${roomMeta.id}:${inviteText}`, now);
      const msg = this._appendMessage(chanCheck.channel, {
        kind: "invite",
        nick: senderNick,
        text: inviteText,
        room_id: roomMeta.id,
        system: roomMeta.system,
        title: roomMeta.title,
        now,
      });
      return {
        ok: true,
        status: 201,
        data: { ok: true, message: msg, next_id: this.lastId },
      };
    }

    // Normal chat or /me action
    if (effectiveKind !== "chat" && effectiveKind !== "action") {
      return {
        ok: false,
        status: 400,
        error: "invalid_kind",
        message: "kind must be chat, action, invite, nick, or heartbeat",
      };
    }

    if (!payloadText) {
      return { ok: false, status: 400, error: "empty_message", message: "Message text cannot be empty" };
    }
    if (payloadText.length > this.config.loungeMaxMessageLen) {
      return {
        ok: false,
        status: 400,
        error: "message_too_long",
        message: `Message exceeds ${this.config.loungeMaxMessageLen} character cap`,
      };
    }

    const prof = checkProfanity(payloadText, { checkReserved: false });
    if (!prof.ok) {
      return {
        ok: false,
        status: 400,
        error: "profanity_rejected",
        message: "Message contains disallowed language",
      };
    }

    const rl = this._checkChatRateLimit(senderKey, ip, `${effectiveKind}:${payloadText}`, now);
    if (!rl.ok) return rl;

    this.touchPresence(
      { player, clientId: cleanClientId, ip, nick: senderNick, status, game, roomId: explicitRoomRef, region },
      now
    );

    this._recordChatSent(senderKey, ip, `${effectiveKind}:${payloadText}`, now);
    const msg = this._appendMessage(chanCheck.channel, {
      kind: effectiveKind,
      nick: senderNick,
      text: payloadText,
      room_id: chanCheck.channel.startsWith("room:") ? chanCheck.channel.slice(5) : "",
      now,
    });

    return {
      ok: true,
      status: 201,
      data: { ok: true, message: msg, next_id: this.lastId },
    };
  }

  // Automatic [ROOM] broadcast into #lobby whenever a public room opens
  handleRoomCreated(room, hostPlayer) {
    if (!room || room.visibility !== "public") return null;
    const now = Date.now();
    const hostNick = hostPlayer && hostPlayer.tag ? hostPlayer.tag : "HOST";
    const sysLabel = String(room.system || "nes").toUpperCase();
    const text = sanitizeShortField(
      `OPENED ${sysLabel}: ${room.title} [${room.code}]`,
      this.config.loungeMaxMessageLen
    );

    if (hostPlayer) {
      this.touchPresence(
        {
          player: hostPlayer,
          nick: hostNick,
          status: "hosting",
          game: room.title,
          roomId: room.id,
          region: room.region || hostPlayer.region,
        },
        now
      );
    }

    return this._appendMessage("lobby", {
      kind: "room",
      nick: hostNick,
      text,
      room_id: room.id,
      system: room.system,
      title: room.title,
      now,
    });
  }

  handleRoomClosed(roomId) {
    if (!roomId) return;
    this.roomChannels.delete(`room:${roomId}`);
  }

  // Authenticated admin commands for POST /v1/admin/lounge
  handleAdminAction(body = {}, now = Date.now()) {
    let action = typeof body.action === "string" ? body.action.trim().toLowerCase() : "";
    let cmdArg = "";

    if (!action && typeof body.command === "string") {
      const cleanCmd = sanitizeAsciiText(body.command);
      const sp = cleanCmd.indexOf(" ");
      const head = (sp >= 0 ? cleanCmd.slice(0, sp) : cleanCmd).toLowerCase();
      cmdArg = sp >= 0 ? cleanCmd.slice(sp + 1).trim() : "";
      if (head === "/announce" || head === "announce") action = "announce";
      else if (head === "/clear-news" || head === "clear-news" || head === "clear_announcements") action = "clear_announcements";
      else if (head === "/kick" || head === "kick") action = "kick";
      else if (head === "/ban" || head === "ban") action = "ban";
      else if (head === "/unban" || head === "unban") action = "unban";
      else if (head === "/clear" || head === "clear" || head === "clear_chat") action = "clear_chat";
    }

    if (action === "clear-news" || action === "clear_news") action = "clear_announcements";
    if (action === "clear") action = "clear_chat";

    if (action === "announce") {
      const rawText = typeof body.text === "string" ? body.text : cmdArg;
      const clean = sanitizeAsciiText(rawText);
      if (!clean) {
        return { ok: false, status: 400, error: "empty_announcement", message: "Announcement text is required" };
      }
      if (clean.length > this.config.loungeMaxMessageLen) {
        return {
          ok: false,
          status: 400,
          error: "message_too_long",
          message: `Announcement exceeds ${this.config.loungeMaxMessageLen} character cap`,
        };
      }
      if (body.replace === true) {
        this.store.clearLoungeAnnouncements();
      }
      const rows = this.store.addLoungeAnnouncement(clean, this.config.loungeMaxAnnouncements);
      this.announcements = rows.map((r) => r.text);
      const msg =
        body.broadcast === false
          ? null
          : this._appendMessage("lobby", {
              kind: "news",
              nick: "NEWS",
              text: clean,
              now,
            });
      return {
        ok: true,
        status: 200,
        data: {
          ok: true,
          action: "announce",
          announcement: clean,
          announcements: this.announcements.slice(),
          message: msg,
          next_id: this.lastId,
        },
      };
    }

    if (action === "clear_announcements") {
      const cleared = this.store.clearLoungeAnnouncements();
      this.announcements = [];
      return {
        ok: true,
        status: 200,
        data: {
          ok: true,
          action: "clear_announcements",
          cleared,
          announcements: [],
        },
      };
    }

    if (action === "kick") {
      const rawTarget =
        body.nick || body.client_id || body.player_id || body.target || (cmdArg ? cmdArg.split(" ")[0] : "");
      const target = sanitizeAsciiText(String(rawTarget || ""));
      if (!target) {
        return { ok: false, status: 400, error: "missing_target", message: "nick, client_id, or target is required" };
      }
      const reason = sanitizeShortField(
        typeof body.reason === "string"
          ? body.reason
          : cmdArg && cmdArg.includes(" ")
            ? cmdArg.slice(cmdArg.indexOf(" ") + 1)
            : "",
        80
      );
      const cooldownSec = Number(body.cooldown_sec);
      const cooldownMs =
        Number.isFinite(cooldownSec) && cooldownSec > 0
          ? cooldownSec * 1000
          : this.config.loungeKickCooldownMs;
      const expiresAt = now + cooldownMs;
      const targetLower = target.toLowerCase();

      let kickedCount = 0;
      for (const [key, entry] of [...this.presence.entries()]) {
        if (
          entry.nick.toLowerCase() === targetLower ||
          entry.clientId.toLowerCase() === targetLower ||
          entry.playerId.toLowerCase() === targetLower
        ) {
          this.presence.delete(key);
          this.kickCooldowns.set(key, expiresAt);
          if (entry.clientId) this.kickCooldowns.set(`c:${entry.clientId.toLowerCase()}`, expiresAt);
          if (entry.playerId) this.kickCooldowns.set(`p:${entry.playerId}`, expiresAt);
          this.kickCooldowns.set(`n:${entry.nick.toLowerCase()}`, expiresAt);
          kickedCount++;
        }
      }
      // Also set cooldown directly on supplied nick/client_id even if not currently polling
      this.kickCooldowns.set(`n:${targetLower}`, expiresAt);
      if (body.client_id) {
        this.kickCooldowns.set(`c:${sanitizeClientId(body.client_id).toLowerCase()}`, expiresAt);
      }

      let notice = null;
      if (body.silent !== true) {
        notice = this._appendMessage("lobby", {
          kind: "sys",
          nick: "SYSTEM",
          text: reason ? `${target} was kicked (${reason})` : `${target} was kicked from Lounge`,
          now,
        });
      }

      return {
        ok: true,
        status: 200,
        data: {
          ok: true,
          action: "kick",
          target,
          kicked_count: kickedCount,
          cooldown_sec: Math.ceil(cooldownMs / 1000),
          message: notice,
        },
      };
    }

    if (action === "ban") {
      let kind = typeof body.kind === "string" ? body.kind.trim().toLowerCase() : "";
      let value = "";
      if (body.ip) {
        kind = "ip";
        value = String(body.ip).trim();
      } else if (body.pubkey) {
        kind = "pubkey";
        value = String(body.pubkey).trim().toLowerCase();
      } else if (body.client_id) {
        kind = "client_id";
        value = sanitizeClientId(body.client_id);
      } else if (body.nick) {
        kind = "nick";
        value = sanitizeAsciiText(body.nick);
      } else {
        const rawTarget = String(body.target || (cmdArg ? cmdArg.split(" ")[0] : "")).trim();
        if (rawTarget) {
          if (!kind) {
            if (/^\d{1,3}(\.\d{1,3}){3}$/.test(rawTarget)) kind = "ip";
            else if (/^[0-9a-fA-F]{64}$/.test(rawTarget)) kind = "pubkey";
            else kind = "nick";
          }
          value = kind === "ip" ? rawTarget : sanitizeAsciiText(rawTarget);
        }
      }

      if (!["nick", "client_id", "ip", "pubkey"].includes(kind) || !value) {
        return {
          ok: false,
          status: 400,
          error: "missing_target",
          message: "Ban requires nick, client_id, ip, pubkey, or target",
        };
      }

      const mode = body.mode === "mute" ? "mute" : "ban";
      const reason = sanitizeShortField(
        typeof body.reason === "string"
          ? body.reason
          : cmdArg && cmdArg.includes(" ")
            ? cmdArg.slice(cmdArg.indexOf(" ") + 1)
            : "",
        80
      );
      const expiresAt =
        body.expires_in && Number(body.expires_in) > 0
          ? now + Number(body.expires_in) * 1000
          : null;

      const ban = this.store.addLoungeBan({ kind, value, mode, reason, expiresAt });

      // Remove from live presence immediately
      const valLower = value.toLowerCase();
      for (const [key, entry] of [...this.presence.entries()]) {
        if (
          (kind === "nick" && entry.nick.toLowerCase() === valLower) ||
          (kind === "client_id" && entry.clientId.toLowerCase() === valLower) ||
          (kind === "ip" && entry.ip === value)
        ) {
          this.presence.delete(key);
        }
      }

      // If IP or pubkey full ban, also mirror into main server ban table
      if (mode === "ban" && (kind === "ip" || kind === "pubkey")) {
        this.store.addBan({ kind, value, reason, expiresAt });
        if (kind === "pubkey" && this.lobby) {
          const p = this.store.getPlayerByPubkey(value);
          if (p) this.lobby.handlePlayerBanned(p.player_id);
        }
      }

      return {
        ok: true,
        status: 200,
        data: { ok: true, action: "ban", ban },
      };
    }

    if (action === "unban") {
      const kind = typeof body.kind === "string" ? body.kind.trim().toLowerCase() : null;
      const value = body.ip || body.pubkey || body.client_id || body.nick || body.target || cmdArg;
      if (!value || !String(value).trim()) {
        return { ok: false, status: 400, error: "missing_target", message: "Target to unban is required" };
      }
      const trimmed = String(value).trim();
      let removed = this.store.removeLoungeBan({ kind, value: trimmed });
      if (kind === "ip" || kind === "pubkey") {
        removed = this.store.removeBan({ kind, value: trimmed }) || removed;
      } else if (!kind) {
        if (/^\d{1,3}(\.\d{1,3}){3}$/.test(trimmed)) {
          removed = this.store.removeBan({ kind: "ip", value: trimmed }) || removed;
        } else if (/^[0-9a-fA-F]{64}$/.test(trimmed)) {
          removed = this.store.removeBan({ kind: "pubkey", value: trimmed }) || removed;
        }
      }
      // Also clear any kick cooldowns for this target
      const lower = trimmed.toLowerCase();
      this.kickCooldowns.delete(`n:${lower}`);
      this.kickCooldowns.delete(`c:${lower}`);
      this.kickCooldowns.delete(`p:${lower}`);
      return {
        ok: true,
        status: 200,
        data: { ok: true, action: "unban", target: trimmed, removed },
      };
    }

    if (action === "clear_chat") {
      const rawChan = body.channel !== undefined ? body.channel : cmdArg || "lobby";
      if (String(rawChan).trim().toLowerCase() === "all") {
        const clearedLobby = this.lobbyMessages.length;
        this.lobbyMessages = [];
        this.store.clearLoungeLobbyMessages();
        let clearedRooms = 0;
        for (const bucket of this.roomChannels.values()) clearedRooms += bucket.messages.length;
        this.roomChannels.clear();
        return {
          ok: true,
          status: 200,
          data: { ok: true, action: "clear_chat", channel: "all", cleared: clearedLobby + clearedRooms },
        };
      }
      const chanCheck = this.normalizeChannel(rawChan);
      if (!chanCheck.ok) {
        return { ok: false, status: 400, error: chanCheck.error, message: chanCheck.message };
      }
      let cleared = 0;
      if (chanCheck.channel === "lobby") {
        cleared = this.lobbyMessages.length;
        this.lobbyMessages = [];
        this.store.clearLoungeLobbyMessages();
      } else {
        const bucket = this.roomChannels.get(chanCheck.channel);
        if (bucket) {
          cleared = bucket.messages.length;
          bucket.messages = [];
        }
      }
      return {
        ok: true,
        status: 200,
        data: { ok: true, action: "clear_chat", channel: chanCheck.channel, cleared },
      };
    }

    return {
      ok: false,
      status: 400,
      error: "invalid_action",
      message: "Supported actions: announce, clear_announcements, kick, ban, unban, clear_chat",
    };
  }

  getAdminOverview(now = Date.now()) {
    const { online, online_count } = this.getOnlineList(now);
    return {
      ok: true,
      next_id: this.lastId,
      announcements: this.announcements.slice(),
      lobby_message_count: this.lobbyMessages.length,
      active_room_channels: this.roomChannels.size,
      online_count,
      online,
      bans: this.store.listLoungeBans(now),
    };
  }

  prunePresence(now = Date.now()) {
    const ttl = this.config.loungePresenceTtlMs;
    let removed = 0;
    for (const [key, entry] of this.presence) {
      if (now - entry.lastSeenAt > ttl) {
        this.presence.delete(key);
        removed++;
      }
    }
    return removed;
  }

  pruneExpired(now = Date.now()) {
    this.prunePresence(now);
    for (const [k, exp] of this.kickCooldowns) {
      if (now >= exp) this.kickCooldowns.delete(k);
    }
    const burstWin = this.config.loungeChatBurstWindowMs;
    for (const [k, list] of this.chatBurstTimestamps) {
      const kept = list.filter((t) => now - t < burstWin);
      if (kept.length === 0) this.chatBurstTimestamps.delete(k);
      else this.chatBurstTimestamps.set(k, kept);
    }
    const dupWin = this.config.loungeDuplicateWindowMs;
    for (const [k, entry] of this.lastChatText) {
      if (now - entry.at >= dupWin) this.lastChatText.delete(k);
    }
    const minInt = Math.max(this.config.loungeChatMinIntervalMs, 60_000);
    for (const [k, t] of this.lastChatAt) {
      if (now - t >= minInt) this.lastChatAt.delete(k);
    }
    const roomTtl = this.config.loungeRoomChannelTtlMs;
    for (const [chan, bucket] of this.roomChannels) {
      if (now - bucket.updatedAt > roomTtl) {
        this.roomChannels.delete(chan);
      }
    }
  }
}
