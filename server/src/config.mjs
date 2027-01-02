// Configuration and strict Scanline wired-in emulator registry.
// ZERO ROMs, ZERO BIOS, ZERO copyrighted files ever touch this server.

export const REGIONS = Object.freeze(["US-E", "US-W", "EU", "JP", "OTHER"]);

export const BADGE_COLORS = Object.freeze([
  "gold",
  "green",
  "blue",
  "red",
  "purple",
  "cyan",
  "orange",
  "pink",
]);

export const BADGE_ICONS = Object.freeze([
  "crt",
  "pad",
  "cart",
  "star",
  "bolt",
  "crown",
]);

export const VIDEO_TIMINGS = Object.freeze(["ntsc", "pal"]);
export const ORIENTATIONS = Object.freeze(["horizontal", "tate"]);
export const NETPLAY_MODES = Object.freeze(["lockstep", "rollback"]);
export const ROOM_VISIBILITIES = Object.freeze(["public", "private"]);
export const ROOM_MOD_FILTERS = Object.freeze(["all", "classic", "modded"]);
export const ROOM_SYSTEM_FILTERS = Object.freeze(["all", "nes", "snes", "genesis", "arcade", "tate"]);
export const PATCH_FORMATS = Object.freeze(["ips", "bps"]);

// Unambiguous 32-character room code alphabet (no 0/O/1/I).
export const ROOM_CODE_ALPHABET = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
export const ROOM_CODE_LENGTH = 4;

// Strictly ONLY emulators already wired into Scanline:
// NES/FDS via FCEUGX, SNES via SNES9XGX, Genesis via Genesis Plus GX (genplus-gx),
// and Arcade/TATE via the 5 wired-in RetroArch libretro cores across 9 Horizontal + TATE slots
// (fbalpha2012_cps1, fbalpha2012_cps2, fbalpha2012_neogeo [horizontal-only], fbalpha2012, mame2003_plus).
export const WIRED_ENGINES = Object.freeze({
  nes: Object.freeze({
    engines: Object.freeze(["fceugx"]),
    defaultEngine: "fceugx",
    active: true,
    maxPlayers: 2,
    inputBytes: 1,
    orientation: "horizontal",
  }),
  fds: Object.freeze({
    engines: Object.freeze(["fceugx"]),
    defaultEngine: "fceugx",
    active: true,
    maxPlayers: 2,
    inputBytes: 1,
    orientation: "horizontal",
  }),
  snes: Object.freeze({
    engines: Object.freeze(["snes9xgx"]),
    defaultEngine: "snes9xgx",
    active: true,
    maxPlayers: 2,
    inputBytes: 2,
    orientation: "horizontal",
  }),
  genesis: Object.freeze({
    engines: Object.freeze(["genplus-gx"]),
    defaultEngine: "genplus-gx",
    active: true,
    maxPlayers: 2,
    inputBytes: 2,
    orientation: "horizontal",
  }),
  arcade: Object.freeze({
    engines: Object.freeze([
      "fbalpha2012_cps1",
      "fbalpha2012_cps2",
      "fbalpha2012_neogeo",
      "fbalpha2012",
      "mame2003_plus",
    ]),
    defaultEngine: "fbalpha2012",
    active: true,
    maxPlayers: 2,
    inputBytes: 2,
    orientation: "horizontal",
  }),
  tate: Object.freeze({
    engines: Object.freeze([
      "fbalpha2012_cps1",
      "fbalpha2012_cps2",
      "fbalpha2012",
      "mame2003_plus",
    ]),
    defaultEngine: "fbalpha2012",
    active: true,
    maxPlayers: 2,
    inputBytes: 2,
    orientation: "tate",
  }),
  sms: Object.freeze({
    engines: Object.freeze(["genplus-gx"]),
    defaultEngine: "genplus-gx",
    active: false,
    maxPlayers: 2,
    inputBytes: 1,
  }),
  gg: Object.freeze({
    engines: Object.freeze(["genplus-gx"]),
    defaultEngine: "genplus-gx",
    active: false,
    maxPlayers: 2,
    inputBytes: 1,
  }),
  gb: Object.freeze({
    engines: Object.freeze(["vbagx"]),
    defaultEngine: "vbagx",
    active: false,
    maxPlayers: 2,
    inputBytes: 1,
  }),
  gbc: Object.freeze({
    engines: Object.freeze(["vbagx"]),
    defaultEngine: "vbagx",
    active: false,
    maxPlayers: 2,
    inputBytes: 1,
  }),
  gba: Object.freeze({
    engines: Object.freeze(["vbagx"]),
    defaultEngine: "vbagx",
    active: false,
    maxPlayers: 2,
    inputBytes: 2,
  }),
  ps1: Object.freeze({
    engines: Object.freeze(["wiistation"]),
    defaultEngine: "wiistation",
    active: false,
    maxPlayers: 2,
    inputBytes: 2,
  }),
});

export function validateSystemEngine(system, engine, { allowInactive = false } = {}) {
  if (typeof system !== "string" || typeof engine !== "string") {
    return { ok: false, error: "unsupported_engine", message: "system and engine are required strings" };
  }
  const sys = system.trim().toLowerCase();
  const eng = engine.trim().toLowerCase();
  const entry = WIRED_ENGINES[sys];
  if (!entry || !entry.engines.includes(eng)) {
    return {
      ok: false,
      error: "unsupported_engine",
      message:
        "Only Scanline wired-in emulators are supported (nes/fceugx, snes/snes9xgx, genesis/genplus-gx, arcade|tate: fbalpha2012_cps1, fbalpha2012_cps2, fbalpha2012_neogeo [horiz], fbalpha2012, mame2003_plus)",
    };
  }
  if (!entry.active && !allowInactive) {
    return {
      ok: false,
      error: "engine_not_enabled",
      message: `System '${sys}' (${eng}) is not enabled yet; active wired engines: nes/fceugx, snes/snes9xgx, genesis/genplus-gx, arcade|tate (5 wired-in cores)`,
    };
  }
  return {
    ok: true,
    system: sys,
    engine: eng,
    maxPlayers: entry.maxPlayers,
    inputBytes: entry.inputBytes ?? 1,
    orientation: entry.orientation ?? "horizontal",
  };
}

export function loadConfig(overrides = {}) {
  const env = process.env;
  return {
    httpHost: overrides.httpHost ?? env.HTTP_HOST ?? "0.0.0.0",
    httpPort: overrides.httpPort ?? Number(env.HTTP_PORT ?? 8080),
    udpHost: overrides.udpHost ?? env.UDP_HOST ?? "0.0.0.0",
    udpPort: overrides.udpPort ?? Number(env.UDP_PORT ?? 4242),
    relayPublicHost: overrides.relayPublicHost ?? env.RELAY_PUBLIC_HOST ?? "127.0.0.1",
    dbPath: overrides.dbPath ?? env.DB_PATH ?? "./data/scanline-online.db",
    tlsCertPath: overrides.tlsCertPath ?? env.TLS_CERT_PATH ?? null,
    tlsKeyPath: overrides.tlsKeyPath ?? env.TLS_KEY_PATH ?? null,
    adminKey: overrides.adminKey ?? env.ADMIN_KEY ?? null,
    loungeAdminToken:
      overrides.loungeAdminToken ?? env.LOUNGE_ADMIN_TOKEN ?? overrides.adminKey ?? env.ADMIN_KEY ?? null,
    allowInactiveEngines: overrides.allowInactiveEngines ?? env.ALLOW_INACTIVE_ENGINES === "1",
    challengeTtlMs: overrides.challengeTtlMs ?? Number(env.CHALLENGE_TTL_MS ?? 60_000),
    tokenTtlMs: overrides.tokenTtlMs ?? Number(env.TOKEN_TTL_MS ?? 24 * 60 * 60 * 1000),
    roomTtlMs: overrides.roomTtlMs ?? Number(env.ROOM_TTL_MS ?? 120_000),
    launchTtlMs: overrides.launchTtlMs ?? Number(env.LAUNCH_TTL_MS ?? 90_000),
    sessionIdleTimeoutMs: overrides.sessionIdleTimeoutMs ?? Number(env.SESSION_IDLE_TIMEOUT_MS ?? 30_000),
    presenceOnlineMs: overrides.presenceOnlineMs ?? Number(env.PRESENCE_ONLINE_MS ?? 90_000),
    loungePresenceTtlMs: overrides.loungePresenceTtlMs ?? Number(env.LOUNGE_PRESENCE_TTL_MS ?? 50_000),
    loungeMaxScrollback: overrides.loungeMaxScrollback ?? Number(env.LOUNGE_MAX_SCROLLBACK ?? 40),
    loungeMaxMessageLen: overrides.loungeMaxMessageLen ?? Number(env.LOUNGE_MAX_MESSAGE_LEN ?? 120),
    loungeMaxAnnouncements: overrides.loungeMaxAnnouncements ?? Number(env.LOUNGE_MAX_ANNOUNCEMENTS ?? 5),
    loungeMaxOnlineList: overrides.loungeMaxOnlineList ?? Number(env.LOUNGE_MAX_ONLINE_LIST ?? 40),
    loungeChatMinIntervalMs: overrides.loungeChatMinIntervalMs ?? Number(env.LOUNGE_CHAT_MIN_INTERVAL_MS ?? 2_000),
    loungeChatBurstWindowMs: overrides.loungeChatBurstWindowMs ?? Number(env.LOUNGE_CHAT_BURST_WINDOW_MS ?? 15_000),
    loungeChatBurstMax: overrides.loungeChatBurstMax ?? Number(env.LOUNGE_CHAT_BURST_MAX ?? 5),
    loungeDuplicateWindowMs: overrides.loungeDuplicateWindowMs ?? Number(env.LOUNGE_DUPLICATE_WINDOW_MS ?? 30_000),
    loungeKickCooldownMs: overrides.loungeKickCooldownMs ?? Number(env.LOUNGE_KICK_COOLDOWN_MS ?? 60_000),
    loungeRoomChannelTtlMs: overrides.loungeRoomChannelTtlMs ?? Number(env.LOUNGE_ROOM_CHANNEL_TTL_MS ?? 300_000),
    cleanupIntervalMs: overrides.cleanupIntervalMs ?? Number(env.CLEANUP_INTERVAL_MS ?? 5_000),
    maxHttpBodyBytes: overrides.maxHttpBodyBytes ?? Number(env.MAX_HTTP_BODY_BYTES ?? 4096),
    maxPatchBytes: overrides.maxPatchBytes ?? Number(env.MAX_PATCH_BYTES ?? 256 * 1024),
    maxPublicRoomsPage: overrides.maxPublicRoomsPage ?? Number(env.MAX_PUBLIC_ROOMS_PAGE ?? 20),
    httpRateLimitWindowMs: overrides.httpRateLimitWindowMs ?? Number(env.HTTP_RATE_WINDOW_MS ?? 60_000),
    httpRateLimitMax: overrides.httpRateLimitMax ?? Number(env.HTTP_RATE_MAX ?? 180),
    authRateLimitMax: overrides.authRateLimitMax ?? Number(env.AUTH_RATE_MAX ?? 40),
    udpMaxPpsPerPeer: overrides.udpMaxPpsPerPeer ?? Number(env.UDP_MAX_PPS_PER_PEER ?? 240),
    udpBurstPerPeer: overrides.udpBurstPerPeer ?? Number(env.UDP_BURST_PER_PEER ?? 80),
    udpMaxBadPpsPerIp: overrides.udpMaxBadPpsPerIp ?? Number(env.UDP_MAX_BAD_PPS_PER_IP ?? 30),
    trustProxy: overrides.trustProxy ?? env.TRUST_PROXY === "1",
  };
}
