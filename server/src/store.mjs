import fs from "node:fs";
import path from "node:path";
import { DatabaseSync } from "node:sqlite";
import { BADGE_COLORS, BADGE_ICONS, REGIONS } from "./config.mjs";
import { isHexOfBytes, randomHex } from "./crypto.mjs";
import { validateGamerTag } from "./profanity.mjs";

export class Store {
  constructor(dbPath = ":memory:") {
    this.dbPath = dbPath;
    if (dbPath !== ":memory:") {
      fs.mkdirSync(path.dirname(path.resolve(dbPath)), { recursive: true });
    }
    this.db = new DatabaseSync(dbPath);
    this.db.exec("PRAGMA foreign_keys = ON;");
    if (dbPath !== ":memory:") {
      this.db.exec("PRAGMA journal_mode = WAL;");
    }
    this._initSchema();

    // Ephemeral auth state (never persisted to disk).
    this.challenges = new Map(); // challengeHex -> { pubkey, expiresAt }
    this.tokens = new Map(); // tokenHex -> { playerId, pubkey, expiresAt }
  }

  _initSchema() {
    this.db.exec(`
      CREATE TABLE IF NOT EXISTS players (
        id TEXT PRIMARY KEY,
        pubkey TEXT UNIQUE NOT NULL,
        tag TEXT NOT NULL,
        discriminator TEXT NOT NULL,
        color TEXT NOT NULL DEFAULT 'gold',
        icon TEXT NOT NULL DEFAULT 'crt',
        region TEXT NOT NULL DEFAULT 'US-E',
        profile_set INTEGER NOT NULL DEFAULT 0,
        created_at INTEGER NOT NULL,
        last_seen_at INTEGER NOT NULL,
        UNIQUE(tag, discriminator)
      );

      CREATE TABLE IF NOT EXISTS friends (
        player_id TEXT NOT NULL,
        friend_id TEXT NOT NULL,
        created_at INTEGER NOT NULL,
        PRIMARY KEY (player_id, friend_id),
        FOREIGN KEY (player_id) REFERENCES players(id) ON DELETE CASCADE,
        FOREIGN KEY (friend_id) REFERENCES players(id) ON DELETE CASCADE
      );

      CREATE TABLE IF NOT EXISTS blocks (
        blocker_id TEXT NOT NULL,
        blocked_id TEXT NOT NULL,
        created_at INTEGER NOT NULL,
        PRIMARY KEY (blocker_id, blocked_id),
        FOREIGN KEY (blocker_id) REFERENCES players(id) ON DELETE CASCADE,
        FOREIGN KEY (blocked_id) REFERENCES players(id) ON DELETE CASCADE
      );

      CREATE TABLE IF NOT EXISTS bans (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        kind TEXT NOT NULL CHECK(kind IN ('pubkey', 'ip')),
        value TEXT NOT NULL,
        reason TEXT NOT NULL DEFAULT '',
        created_at INTEGER NOT NULL,
        expires_at INTEGER,
        UNIQUE(kind, value)
      );

      CREATE INDEX IF NOT EXISTS idx_players_handle ON players(tag, discriminator);
      CREATE INDEX IF NOT EXISTS idx_blocks_blocked ON blocks(blocked_id);
      CREATE INDEX IF NOT EXISTS idx_bans_lookup ON bans(kind, value);
    `);
  }

  _formatPlayer(row) {
    if (!row) return null;
    return {
      player_id: row.id,
      pubkey: row.pubkey,
      tag: row.tag,
      discriminator: row.discriminator,
      handle: `${row.tag}#${row.discriminator}`,
      color: row.color,
      icon: row.icon,
      region: row.region,
      profile_set: Boolean(row.profile_set),
      last_seen_at: row.last_seen_at,
    };
  }

  _allocateDiscriminator(tag, preferred = null) {
    const check = this.db.prepare("SELECT 1 FROM players WHERE tag = ? AND discriminator = ?");
    if (preferred && /^\d{4}$/.test(preferred)) {
      if (!check.get(tag, preferred)) return preferred;
    }
    for (let i = 0; i < 64; i++) {
      const n = 1 + Math.floor(Math.random() * 9999);
      const disc = String(n).padStart(4, "0");
      if (!check.get(tag, disc)) return disc;
    }
    // Deterministic fallback sweep if random probes collide.
    for (let n = 1; n <= 9999; n++) {
      const disc = String(n).padStart(4, "0");
      if (!check.get(tag, disc)) return disc;
    }
    throw new Error("No available discriminator for tag");
  }

  // --- Auth challenges & bearer tokens ---

  issueChallenge(pubkeyHex, ttlMs) {
    const pub = pubkeyHex.toLowerCase();
    const challenge = randomHex(32);
    const expiresAt = Date.now() + ttlMs;
    this.challenges.set(challenge, { pubkey: pub, expiresAt });
    return { challenge, expiresAt };
  }

  consumeChallenge(pubkeyHex, challengeHex) {
    const entry = this.challenges.get(challengeHex);
    if (!entry) return false;
    // Always delete on first attempt (single-use anti-replay).
    this.challenges.delete(challengeHex);
    if (Date.now() > entry.expiresAt) return false;
    return entry.pubkey === pubkeyHex.toLowerCase();
  }

  issueToken(player, ttlMs) {
    const token = randomHex(32);
    const expiresAt = Date.now() + ttlMs;
    this.tokens.set(token, {
      playerId: player.player_id,
      pubkey: player.pubkey,
      expiresAt,
    });
    return { token, expiresAt };
  }

  getTokenSession(tokenHex) {
    if (typeof tokenHex !== "string" || !isHexOfBytes(tokenHex, 32)) return null;
    const entry = this.tokens.get(tokenHex);
    if (!entry) return null;
    if (Date.now() > entry.expiresAt) {
      this.tokens.delete(tokenHex);
      return null;
    }
    return entry;
  }

  revokeToken(tokenHex) {
    return this.tokens.delete(tokenHex);
  }

  revokeAllTokensForPlayer(playerId) {
    for (const [tok, entry] of this.tokens) {
      if (entry.playerId === playerId) this.tokens.delete(tok);
    }
  }

  revokeAllTokensForPubkey(pubkeyHex) {
    const pub = pubkeyHex.toLowerCase();
    for (const [tok, entry] of this.tokens) {
      if (entry.pubkey === pub) this.tokens.delete(tok);
    }
  }

  // --- Players & Profiles ---

  getPlayerById(playerId) {
    const row = this.db.prepare("SELECT * FROM players WHERE id = ?").get(playerId);
    return this._formatPlayer(row);
  }

  getPlayerByPubkey(pubkeyHex) {
    const row = this.db.prepare("SELECT * FROM players WHERE pubkey = ?").get(pubkeyHex.toLowerCase());
    return this._formatPlayer(row);
  }

  getPlayerByHandle(handle) {
    if (typeof handle !== "string") return null;
    const m = /^([A-Za-z0-9_-]{3,12})#(\d{4})$/.exec(handle.trim());
    if (!m) return null;
    const tag = m[1].toUpperCase();
    const disc = m[2];
    const row = this.db
      .prepare("SELECT * FROM players WHERE tag = ? AND discriminator = ?")
      .get(tag, disc);
    return this._formatPlayer(row);
  }

  getOrCreatePlayerByPubkey(pubkeyHex) {
    const pub = pubkeyHex.toLowerCase();
    const existing = this.getPlayerByPubkey(pub);
    const now = Date.now();
    if (existing) {
      this.db.prepare("UPDATE players SET last_seen_at = ? WHERE id = ?").run(now, existing.player_id);
      return { player: { ...existing, last_seen_at: now }, created: false };
    }
    const id = randomHex(8);
    const defaultTag = "PLAYER";
    const disc = this._allocateDiscriminator(defaultTag);
    this.db
      .prepare(
        `INSERT INTO players (id, pubkey, tag, discriminator, color, icon, region, profile_set, created_at, last_seen_at)
         VALUES (?, ?, ?, ?, 'gold', 'crt', 'US-E', 0, ?, ?)`
      )
      .run(id, pub, defaultTag, disc, now, now);
    return { player: this.getPlayerById(id), created: true };
  }

  touchPresence(playerId, now = Date.now()) {
    this.db.prepare("UPDATE players SET last_seen_at = ? WHERE id = ?").run(now, playerId);
  }

  updateProfile(playerId, updates) {
    const current = this.getPlayerById(playerId);
    if (!current) {
      return { ok: false, status: 404, error: "not_found", message: "Player not found" };
    }

    let nextTag = current.tag;
    let nextDisc = current.discriminator;
    let nextColor = current.color;
    let nextIcon = current.icon;
    let nextRegion = current.region;
    let nextProfileSet = current.profile_set ? 1 : 0;

    if (updates.tag !== undefined) {
      const check = validateGamerTag(updates.tag);
      if (!check.ok) {
        return { ok: false, status: 400, error: check.error, message: check.message };
      }
      if (check.tag !== current.tag) {
        nextTag = check.tag;
        nextDisc = this._allocateDiscriminator(nextTag, current.discriminator);
      }
      nextProfileSet = 1;
    }

    if (updates.color !== undefined) {
      if (typeof updates.color !== "string" || !BADGE_COLORS.includes(updates.color.toLowerCase())) {
        return {
          ok: false,
          status: 400,
          error: "invalid_color",
          message: `color must be one of: ${BADGE_COLORS.join(", ")}`,
        };
      }
      nextColor = updates.color.toLowerCase();
    }

    if (updates.icon !== undefined) {
      if (typeof updates.icon !== "string" || !BADGE_ICONS.includes(updates.icon.toLowerCase())) {
        return {
          ok: false,
          status: 400,
          error: "invalid_icon",
          message: `icon must be one of: ${BADGE_ICONS.join(", ")}`,
        };
      }
      nextIcon = updates.icon.toLowerCase();
    }

    if (updates.region !== undefined) {
      if (typeof updates.region !== "string" || !REGIONS.includes(updates.region.toUpperCase())) {
        return {
          ok: false,
          status: 400,
          error: "invalid_region",
          message: `region must be one of: ${REGIONS.join(", ")}`,
        };
      }
      nextRegion = updates.region.toUpperCase();
    }

    const now = Date.now();
    this.db
      .prepare(
        `UPDATE players
         SET tag = ?, discriminator = ?, color = ?, icon = ?, region = ?, profile_set = ?, last_seen_at = ?
         WHERE id = ?`
      )
      .run(nextTag, nextDisc, nextColor, nextIcon, nextRegion, nextProfileSet, now, playerId);

    return { ok: true, profile: this.getPlayerById(playerId) };
  }

  // --- Friends & Blocks ---

  isBlockedEitherWay(playerA, playerB) {
    if (!playerA || !playerB || playerA === playerB) return false;
    const row = this.db
      .prepare(
        `SELECT 1 FROM blocks
         WHERE (blocker_id = ? AND blocked_id = ?) OR (blocker_id = ? AND blocked_id = ?)
         LIMIT 1`
      )
      .get(playerA, playerB, playerB, playerA);
    return Boolean(row);
  }

  getBlockedSetFor(playerId) {
    const rows = this.db
      .prepare(
        `SELECT blocked_id AS other_id FROM blocks WHERE blocker_id = ?
         UNION
         SELECT blocker_id AS other_id FROM blocks WHERE blocked_id = ?`
      )
      .all(playerId, playerId);
    const set = new Set();
    for (const r of rows) set.add(r.other_id);
    return set;
  }

  addFriend(playerId, targetId) {
    if (playerId === targetId) {
      return { ok: false, status: 400, error: "invalid_friend", message: "Cannot add yourself as a friend" };
    }
    const target = this.getPlayerById(targetId);
    if (!target) {
      return { ok: false, status: 404, error: "not_found", message: "Target player not found" };
    }
    if (this.isBlockedEitherWay(playerId, targetId)) {
      return { ok: false, status: 403, error: "blocked", message: "Cannot friend a blocked player" };
    }
    this.db
      .prepare("INSERT OR IGNORE INTO friends (player_id, friend_id, created_at) VALUES (?, ?, ?)")
      .run(playerId, targetId, Date.now());
    return { ok: true, friend: target };
  }

  removeFriend(playerId, targetId) {
    const info = this.db
      .prepare("DELETE FROM friends WHERE player_id = ? AND friend_id = ?")
      .run(playerId, targetId);
    return info.changes > 0;
  }

  listFriends(playerId) {
    const rows = this.db
      .prepare(
        `SELECT p.* FROM friends f
         JOIN players p ON p.id = f.friend_id
         WHERE f.player_id = ?
         ORDER BY p.tag ASC, p.discriminator ASC`
      )
      .all(playerId);
    return rows.map((r) => this._formatPlayer(r));
  }

  addBlock(blockerId, blockedId) {
    if (blockerId === blockedId) {
      return { ok: false, status: 400, error: "invalid_block", message: "Cannot block yourself" };
    }
    const target = this.getPlayerById(blockedId);
    if (!target) {
      return { ok: false, status: 404, error: "not_found", message: "Target player not found" };
    }
    const now = Date.now();
    this.db
      .prepare("INSERT OR IGNORE INTO blocks (blocker_id, blocked_id, created_at) VALUES (?, ?, ?)")
      .run(blockerId, blockedId, now);
    // Blocking automatically severs friendships in both directions.
    this.db
      .prepare(
        "DELETE FROM friends WHERE (player_id = ? AND friend_id = ?) OR (player_id = ? AND friend_id = ?)"
      )
      .run(blockerId, blockedId, blockedId, blockerId);
    return { ok: true, blocked: target };
  }

  removeBlock(blockerId, blockedId) {
    const info = this.db
      .prepare("DELETE FROM blocks WHERE blocker_id = ? AND blocked_id = ?")
      .run(blockerId, blockedId);
    return info.changes > 0;
  }

  listBlocks(blockerId) {
    const rows = this.db
      .prepare(
        `SELECT p.*, b.created_at AS blocked_at FROM blocks b
         JOIN players p ON p.id = b.blocked_id
         WHERE b.blocker_id = ?
         ORDER BY b.created_at DESC`
      )
      .all(blockerId);
    return rows.map((r) => ({
      player_id: r.id,
      handle: `${r.tag}#${r.discriminator}`,
      tag: r.tag,
      discriminator: r.discriminator,
      color: r.color,
      icon: r.icon,
      blocked_at: r.blocked_at,
    }));
  }

  // --- Admin Banlist (pubkey / IP) ---

  addBan({ kind, value, reason = "", expiresAt = null }) {
    const normVal = kind === "pubkey" ? value.toLowerCase() : value.trim();
    const now = Date.now();
    this.db
      .prepare(
        `INSERT INTO bans (kind, value, reason, created_at, expires_at)
         VALUES (?, ?, ?, ?, ?)
         ON CONFLICT(kind, value) DO UPDATE SET reason = excluded.reason, created_at = excluded.created_at, expires_at = excluded.expires_at`
      )
      .run(kind, normVal, reason, now, expiresAt);
    if (kind === "pubkey") {
      this.revokeAllTokensForPubkey(normVal);
    }
    return { kind, value: normVal, reason, created_at: now, expires_at: expiresAt };
  }

  removeBan({ kind, value }) {
    const normVal = kind === "pubkey" ? value.toLowerCase() : value.trim();
    const info = this.db
      .prepare("DELETE FROM bans WHERE kind = ? AND value = ?")
      .run(kind, normVal);
    return info.changes > 0;
  }

  isBanned({ pubkey = null, ip = null }, now = Date.now()) {
    if (pubkey) {
      const row = this.db
        .prepare("SELECT reason, expires_at FROM bans WHERE kind = 'pubkey' AND value = ?")
        .get(pubkey.toLowerCase());
      if (row) {
        if (row.expires_at === null || row.expires_at > now) {
          return { banned: true, kind: "pubkey", reason: row.reason };
        }
        this.db.prepare("DELETE FROM bans WHERE kind = 'pubkey' AND value = ?").run(pubkey.toLowerCase());
      }
    }
    if (ip) {
      const cleanIp = ip.trim();
      const row = this.db
        .prepare("SELECT reason, expires_at FROM bans WHERE kind = 'ip' AND value = ?")
        .get(cleanIp);
      if (row) {
        if (row.expires_at === null || row.expires_at > now) {
          return { banned: true, kind: "ip", reason: row.reason };
        }
        this.db.prepare("DELETE FROM bans WHERE kind = 'ip' AND value = ?").run(cleanIp);
      }
    }
    return { banned: false };
  }

  listBans(now = Date.now()) {
    this.db.prepare("DELETE FROM bans WHERE expires_at IS NOT NULL AND expires_at <= ?").run(now);
    return this.db.prepare("SELECT kind, value, reason, created_at, expires_at FROM bans ORDER BY created_at DESC").all();
  }

  pruneExpired(now = Date.now()) {
    for (const [k, v] of this.challenges) {
      if (now > v.expiresAt) this.challenges.delete(k);
    }
    for (const [k, v] of this.tokens) {
      if (now > v.expiresAt) this.tokens.delete(k);
    }
    this.db.prepare("DELETE FROM bans WHERE expires_at IS NOT NULL AND expires_at <= ?").run(now);
  }

  close() {
    this.challenges.clear();
    this.tokens.clear();
    this.db.close();
  }
}
