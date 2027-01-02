import {
  NETPLAY_MODES,
  ORIENTATIONS,
  PATCH_FORMATS,
  REGIONS,
  ROOM_MOD_FILTERS,
  ROOM_VISIBILITIES,
  VIDEO_TIMINGS,
  WIRED_ENGINES,
  validateSystemEngine,
} from "./config.mjs";
import { generateRoomCode, isHexOfBytes, randomHex, randomUInt32NonZero } from "./crypto.mjs";
import { sanitizePatchName, validatePatchBuffer } from "./patch_validate.mjs";
import { validateRoomTitle } from "./profanity.mjs";

export class LobbyManager {
  constructor({ config, store, relay, onRoomCreated = null, onRoomClosed = null }) {
    this.config = config;
    this.store = store;
    this.relay = relay;
    this.onRoomCreated = onRoomCreated;
    this.onRoomClosed = onRoomClosed;

    this.roomsById = new Map(); // roomId -> room
    this.roomsByCode = new Map(); // 4-char CODE -> room
    this.roomByPlayerId = new Map(); // playerId -> roomId
    this.roomBySessionId = new Map(); // sessionId -> roomId
  }

  _seatName(slot) {
    return slot === 0 ? "P1" : "P2";
  }

  _roleName(slot) {
    return slot === 0 ? "host" : "guest";
  }

  _formatPlayerSlot(slotEntry, hostId) {
    const p = this.store.getPlayerById(slotEntry.playerId);
    if (!p) return null;
    return {
      slot: slotEntry.slot,
      seat: this._seatName(slotEntry.slot),
      player_id: p.player_id,
      handle: p.handle,
      tag: p.tag,
      discriminator: p.discriminator,
      color: p.color,
      icon: p.icon,
      region: p.region,
      ready: slotEntry.ready,
      is_host: p.player_id === hostId,
      base_rom_verified: Boolean(slotEntry.baseRomVerified),
      patch_synced: Boolean(slotEntry.patchSynced),
    };
  }

  _formatPatchMeta(room) {
    if (!room.isModded || !room.patch) return null;
    return {
      name: room.patch.name,
      format: room.patch.format,
      size: room.patch.size,
      sha256: room.patch.sha256,
      available: Boolean(room.ephemeralPatchBuf),
    };
  }

  _formatRoomSummary(room) {
    const host = this.store.getPlayerById(room.hostId);
    const out = {
      id: room.id,
      code: room.code,
      visibility: room.visibility,
      system: room.system,
      engine: room.engine,
      orientation: room.orientation,
      input_bytes: room.inputBytes,
      title: room.title,
      rom_sha256: room.romSha256,
      base_rom_sha256: room.baseRomSha256,
      is_modded: room.isModded,
      patch: this._formatPatchMeta(room),
      region: room.region,
      video_timing: room.videoTiming,
      mode: room.mode,
      delay: room.delay,
      state: room.state,
      players: room.slots.length,
      max_players: room.maxPlayers,
      host: host
        ? {
            player_id: host.player_id,
            handle: host.handle,
            color: host.color,
            icon: host.icon,
            region: host.region,
          }
        : null,
      created_at: room.createdAt,
    };
    if (room.biosName) out.bios_name = room.biosName;
    if (room.biosSha256) out.bios_sha256 = room.biosSha256;
    return out;
  }

  _formatRoomDetail(room, viewerPlayerId = null) {
    const players = room.slots
      .map((s) => this._formatPlayerSlot(s, room.hostId))
      .filter(Boolean);

    const detail = {
      id: room.id,
      code: room.code,
      visibility: room.visibility,
      system: room.system,
      engine: room.engine,
      orientation: room.orientation,
      input_bytes: room.inputBytes,
      title: room.title,
      rom_sha256: room.romSha256,
      base_rom_sha256: room.baseRomSha256,
      is_modded: room.isModded,
      patch: this._formatPatchMeta(room),
      region: room.region,
      video_timing: room.videoTiming,
      mode: room.mode,
      delay: room.delay,
      seed: room.seedHex,
      state: room.state,
      max_players: room.maxPlayers,
      players,
      created_at: room.createdAt,
      updated_at: room.updatedAt,
    };
    if (room.biosName) detail.bios_name = room.biosName;
    if (room.biosSha256) detail.bios_sha256 = room.biosSha256;

    if (room.launch && viewerPlayerId) {
      const slotEntry = room.slots.find((s) => s.playerId === viewerPlayerId);
      if (slotEntry) {
        const token = room.launch.tokensBySlot[slotEntry.slot];
        detail.launch = {
          session_id: room.launch.sessionId,
          udp_token: token,
          slot: slotEntry.slot,
          seat: this._seatName(slotEntry.slot),
          role: this._roleName(slotEntry.slot),
          seed: room.seedHex,
          rom_sha256: room.romSha256,
          base_rom_sha256: room.baseRomSha256,
          is_modded: room.isModded,
          patch: this._formatPatchMeta(room),
          system: room.system,
          engine: room.engine,
          orientation: room.orientation,
          input_bytes: room.inputBytes,
          video_timing: room.videoTiming,
          delay: room.delay,
          mode: room.mode,
          relay_host: this.config.relayPublicHost,
          relay_udp_port: this.relay.getPort(),
          expires_in: Math.max(0, Math.ceil((room.launch.expiresAt - Date.now()) / 1000)),
        };
        if (room.biosName) detail.launch.bios_name = room.biosName;
        if (room.biosSha256) detail.launch.bios_sha256 = room.biosSha256;
      }
    }

    return detail;
  }

  _resolveRoom(idOrCode) {
    if (typeof idOrCode !== "string") return null;
    const trimmed = idOrCode.trim();
    return this.roomsById.get(trimmed) ?? this.roomsByCode.get(trimmed.toUpperCase()) ?? null;
  }

  getRoomMeta(idOrCode) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") return null;
    return {
      id: room.id,
      code: room.code,
      visibility: room.visibility,
      system: room.system,
      engine: room.engine,
      title: room.title,
      state: room.state,
      hostId: room.hostId,
      region: room.region,
    };
  }

  _cancelLaunch(room, reason = "cancelled") {
    if (!room.launch) return;
    const sid = room.launch.sessionId;
    room.launch = null;
    this.roomBySessionId.delete(sid);
    this.relay.destroySession(sid, reason, false);
  }

  _clearEphemeralPatch(room) {
    if (room && room.ephemeralPatchBuf) {
      room.ephemeralPatchBuf.fill(0);
      room.ephemeralPatchBuf = null;
    }
  }

  _closeRoom(room, reason = "closed") {
    if (!room || room.state === "closed") return;
    room.state = "closed";
    this._clearEphemeralPatch(room);
    this._cancelLaunch(room, reason);
    this.roomsById.delete(room.id);
    this.roomsByCode.delete(room.code);
    for (const s of room.slots) {
      if (this.roomByPlayerId.get(s.playerId) === room.id) {
        this.roomByPlayerId.delete(s.playerId);
      }
    }
    room.slots = [];
    if (typeof this.onRoomClosed === "function") {
      try {
        this.onRoomClosed(room.id, reason);
      } catch {
        // Ignore observer errors so room teardown never fails.
      }
    }
  }

  createRoom(hostPlayer, body = {}) {
    const visibility = typeof body.visibility === "string" ? body.visibility.toLowerCase() : "public";
    if (!ROOM_VISIBILITIES.includes(visibility)) {
      return { ok: false, status: 400, error: "invalid_visibility", message: "visibility must be 'public' or 'private'" };
    }

    const sysInput = body.system ?? "nes";
    const sysKey = typeof sysInput === "string" ? sysInput.trim().toLowerCase() : "";
    const engInput = body.engine ?? (WIRED_ENGINES[sysKey]?.defaultEngine ?? "fceugx");
    const engCheck = validateSystemEngine(sysInput, engInput, {
      allowInactive: this.config.allowInactiveEngines,
    });
    if (!engCheck.ok) {
      return { ok: false, status: 400, error: engCheck.error, message: engCheck.message };
    }

    const titleCheck = validateRoomTitle(body.title);
    if (!titleCheck.ok) {
      return { ok: false, status: 400, error: titleCheck.error, message: titleCheck.message };
    }

    if (!isHexOfBytes(body.rom_sha256, 32)) {
      return {
        ok: false,
        status: 400,
        error: "invalid_rom_sha256",
        message: "rom_sha256 must be a 64-character hex SHA-256 digest",
      };
    }
    const romSha256 = body.rom_sha256.toLowerCase();

    // Optional Modded room metadata (user-supplied IPS/BPS patch, never bundled)
    const isModded = Boolean(body.patch) || body.is_modded === true;
    let baseRomSha256 = romSha256;
    let patchMeta = null;

    if (isModded) {
      if (!body.patch || typeof body.patch !== "object" || Array.isArray(body.patch)) {
        return {
          ok: false,
          status: 400,
          error: "invalid_patch_meta",
          message: "Modded rooms require a patch metadata object { name, format, size, sha256 }",
        };
      }
      if (!isHexOfBytes(body.base_rom_sha256, 32)) {
        return {
          ok: false,
          status: 400,
          error: "invalid_base_rom_sha256",
          message: "Modded rooms require a 64-char hex base_rom_sha256",
        };
      }
      baseRomSha256 = body.base_rom_sha256.toLowerCase();

      const nameCheck = sanitizePatchName(body.patch.name);
      if (!nameCheck.ok) {
        return { ok: false, status: 400, error: nameCheck.error, message: nameCheck.message };
      }
      const fmt =
        typeof body.patch.format === "string"
          ? body.patch.format.toLowerCase()
          : nameCheck.format;
      if (!PATCH_FORMATS.includes(fmt) || fmt !== nameCheck.format) {
        return {
          ok: false,
          status: 400,
          error: "invalid_patch_format",
          message: "patch.format must match patch.name extension ('ips' or 'bps')",
        };
      }
      const pSize = Number(body.patch.size);
      if (!Number.isInteger(pSize) || pSize < 8 || pSize > this.config.maxPatchBytes) {
        return {
          ok: false,
          status: pSize > this.config.maxPatchBytes ? 413 : 400,
          error: pSize > this.config.maxPatchBytes ? "patch_too_large" : "invalid_patch_size",
          message: `patch.size must be an integer 8..${this.config.maxPatchBytes} bytes`,
        };
      }
      if (!isHexOfBytes(body.patch.sha256, 32)) {
        return {
          ok: false,
          status: 400,
          error: "invalid_patch_sha256",
          message: "patch.sha256 must be a 64-character hex SHA-256 digest",
        };
      }
      patchMeta = {
        name: nameCheck.name,
        format: fmt,
        size: pSize,
        sha256: body.patch.sha256.toLowerCase(),
      };
    }

    const orientation =
      body.orientation !== undefined
        ? String(body.orientation).trim().toLowerCase()
        : engCheck.orientation;
    if (!ORIENTATIONS.includes(orientation) || orientation !== engCheck.orientation) {
      return {
        ok: false,
        status: 400,
        error: "invalid_orientation",
        message: `orientation for system '${engCheck.system}' must be '${engCheck.orientation}'`,
      };
    }

    // Optional Arcade BIOS metadata (hash & filename only — ZERO BIOS bytes ever touch server).
    let biosName = null;
    let biosSha256 = null;
    const rawBiosName = body.bios_name ?? body.bios?.name ?? null;
    const rawBiosSha = body.bios_sha256 ?? body.bios?.sha256 ?? null;
    if (rawBiosName !== null && rawBiosName !== undefined && rawBiosName !== "") {
      if (
        typeof rawBiosName !== "string" ||
        !/^[A-Za-z0-9_-]{1,28}\.zip$/i.test(rawBiosName.trim())
      ) {
        return {
          ok: false,
          status: 400,
          error: "invalid_bios_name",
          message: "bios_name must be a safe .zip filename (e.g. neogeo.zip)",
        };
      }
      biosName = rawBiosName.trim().toLowerCase();
    }
    if (rawBiosSha !== null && rawBiosSha !== undefined && rawBiosSha !== "") {
      if (!isHexOfBytes(rawBiosSha, 32)) {
        return {
          ok: false,
          status: 400,
          error: "invalid_bios_sha256",
          message: "bios_sha256 must be a 64-character hex SHA-256 digest",
        };
      }
      biosSha256 = rawBiosSha.toLowerCase();
    }

    const region =
      body.region !== undefined ? String(body.region).toUpperCase() : hostPlayer.region;
    if (!REGIONS.includes(region)) {
      return { ok: false, status: 400, error: "invalid_region", message: `region must be one of: ${REGIONS.join(", ")}` };
    }

    const videoTiming =
      body.video_timing !== undefined ? String(body.video_timing).toLowerCase() : "ntsc";
    if (!VIDEO_TIMINGS.includes(videoTiming)) {
      return { ok: false, status: 400, error: "invalid_video_timing", message: "video_timing must be 'ntsc' or 'pal'" };
    }

    const mode = body.mode !== undefined ? String(body.mode).toLowerCase() : "lockstep";
    if (!NETPLAY_MODES.includes(mode)) {
      return { ok: false, status: 400, error: "invalid_mode", message: "mode must be 'lockstep' or 'rollback'" };
    }

    const delay = body.delay !== undefined ? Number(body.delay) : 2;
    if (!Number.isInteger(delay) || delay < 0 || delay > 8) {
      return { ok: false, status: 400, error: "invalid_delay", message: "delay must be an integer 0..8" };
    }

    // If host is already in another room, cleanly leave it first.
    const existingRoomId = this.roomByPlayerId.get(hostPlayer.player_id);
    if (existingRoomId) {
      this.leaveRoom(hostPlayer, existingRoomId);
    }

    const now = Date.now();
    const id = randomHex(8);
    const code = generateRoomCode((c) => this.roomsByCode.has(c));
    const seedHex = randomHex(4);

    const room = {
      id,
      code,
      visibility,
      system: engCheck.system,
      engine: engCheck.engine,
      orientation,
      inputBytes: engCheck.inputBytes,
      biosName,
      biosSha256,
      title: titleCheck.title,
      romSha256,
      baseRomSha256,
      isModded,
      patch: patchMeta,
      ephemeralPatchBuf: null, // Strictly in-memory relay copy only, never persisted to disk
      region,
      videoTiming,
      mode,
      delay,
      seedHex,
      maxPlayers: engCheck.maxPlayers,
      hostId: hostPlayer.player_id,
      state: "waiting", // waiting | launching | in_game | closed
      slots: [
        {
          slot: 0,
          playerId: hostPlayer.player_id,
          ready: false,
          baseRomVerified: true,
          patchSynced: true,
        },
      ],
      kickedIds: new Set(),
      launch: null,
      createdAt: now,
      updatedAt: now,
    };

    this.roomsById.set(room.id, room);
    this.roomsByCode.set(room.code, room);
    this.roomByPlayerId.set(hostPlayer.player_id, room.id);

    if (typeof this.onRoomCreated === "function") {
      try {
        this.onRoomCreated(room, hostPlayer);
      } catch {
        // Ignore observer errors so room creation never fails.
      }
    }

    return { ok: true, room: this._formatRoomDetail(room, hostPlayer.player_id) };
  }

  listPublicRooms(requesterPlayerId, filters = {}) {
    const blocked = this.store.getBlockedSetFor(requesterPlayerId);
    const rawSystem = filters.system ? String(filters.system).trim().toLowerCase() : null;
    const systemFilter = rawSystem && rawSystem !== "all" ? rawSystem : null;
    const rawEngine = filters.engine ? String(filters.engine).trim().toLowerCase() : null;
    const engineFilter = rawEngine && rawEngine !== "all" ? rawEngine : null;
    const rawOrient = filters.orientation ? String(filters.orientation).trim().toLowerCase() : null;
    const orientFilter = rawOrient && ORIENTATIONS.includes(rawOrient) ? rawOrient : null;
    const regionFilter = filters.region ? String(filters.region).toUpperCase() : null;
    const romFilter = filters.rom_sha256 ? String(filters.rom_sha256).toLowerCase() : null;
    const baseRomFilter = filters.base_rom_sha256
      ? String(filters.base_rom_sha256).toLowerCase()
      : null;
    let modFilter = filters.filter ? String(filters.filter).toLowerCase() : "all";
    if (!ROOM_MOD_FILTERS.includes(modFilter)) modFilter = "all";
    const limit = Math.min(
      this.config.maxPublicRoomsPage,
      Math.max(1, Number(filters.limit) || this.config.maxPublicRoomsPage)
    );

    const results = [];
    for (const room of this.roomsById.values()) {
      if (room.visibility !== "public" || room.state === "closed") continue;
      if (systemFilter) {
        if (systemFilter === "nes") {
          if (room.system !== "nes" && room.system !== "fds") continue;
        } else if (room.system !== systemFilter) {
          continue;
        }
      }
      if (engineFilter && room.engine !== engineFilter) continue;
      if (orientFilter && room.orientation !== orientFilter) continue;
      if (regionFilter && room.region !== regionFilter) continue;
      if (romFilter && room.romSha256 !== romFilter) continue;
      if (baseRomFilter && room.baseRomSha256 !== baseRomFilter) continue;
      if (modFilter === "classic" && room.isModded) continue;
      if (modFilter === "modded" && !room.isModded) continue;

      // Exclude rooms hosted by (or containing) anyone blocked either direction.
      if (blocked.has(room.hostId)) continue;
      if (room.slots.some((s) => blocked.has(s.playerId))) continue;

      results.push(this._formatRoomSummary(room));
      if (results.length >= limit) break;
    }

    // Sort waiting rooms first, then newest first.
    results.sort((a, b) => {
      if (a.state !== b.state) return a.state === "waiting" ? -1 : 1;
      return b.created_at - a.created_at;
    });
    return results;
  }

  getRoom(idOrCode, requesterPlayerId) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    const isMember = room.slots.some((s) => s.playerId === requesterPlayerId);
    if (!isMember && this.store.isBlockedEitherWay(requesterPlayerId, room.hostId)) {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    if (isMember) {
      room.updatedAt = Date.now();
    }
    return { ok: true, room: this._formatRoomDetail(room, requesterPlayerId) };
  }

  joinRoom(player, { roomId = null, code = null, romSha256 = null, baseRomSha256 = null, biosSha256 = null }) {
    const lookup = roomId ?? code;
    if (!lookup) {
      return { ok: false, status: 400, error: "missing_room", message: "room_id or code is required" };
    }
    const room = this._resolveRoom(lookup);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }

    // Check mutual block list BEFORE revealing ROM details.
    for (const s of room.slots) {
      if (this.store.isBlockedEitherWay(player.player_id, s.playerId)) {
        return { ok: false, status: 403, error: "blocked", message: "You cannot join this room" };
      }
    }

    if (room.kickedIds.has(player.player_id)) {
      return { ok: false, status: 403, error: "kicked", message: "You were kicked from this room" };
    }

    // Idempotent if already in the room.
    if (room.slots.some((s) => s.playerId === player.player_id)) {
      room.updatedAt = Date.now();
      return { ok: true, room: this._formatRoomDetail(room, player.player_id) };
    }

    if (room.state !== "waiting" || room.slots.length >= room.maxPlayers) {
      return { ok: false, status: 409, error: "room_full", message: "Room is full or already launching" };
    }

    const hasRomSha = isHexOfBytes(romSha256, 32);
    const hasBaseSha = isHexOfBytes(baseRomSha256, 32);
    if (!hasRomSha && !hasBaseSha) {
      return {
        ok: false,
        status: 400,
        error: "invalid_rom_sha256",
        message: "rom_sha256 or base_rom_sha256 must be a 64-character hex SHA-256 digest",
      };
    }

    const suppliedRom = hasRomSha ? romSha256.toLowerCase() : null;
    const suppliedBase = hasBaseSha ? baseRomSha256.toLowerCase() : null;

    let patchSynced = false;
    let baseRomVerified = false;

    if (!room.isModded) {
      if (suppliedRom !== room.romSha256) {
        return {
          ok: false,
          status: 409,
          error: "rom_mismatch",
          message: "ROM SHA-256 does not match room",
          extra: {
            expected_rom_sha256: room.romSha256,
            expected_base_rom_sha256: room.baseRomSha256,
            is_modded: false,
            patch: null,
            title: room.title,
            system: room.system,
            engine: room.engine,
            orientation: room.orientation,
            ...(room.biosName ? { bios_name: room.biosName } : {}),
            ...(room.biosSha256 ? { bios_sha256: room.biosSha256 } : {}),
          },
        };
      }
      if (room.biosSha256 && biosSha256 !== null && biosSha256 !== undefined && biosSha256 !== "") {
        if (!isHexOfBytes(biosSha256, 32) || biosSha256.toLowerCase() !== room.biosSha256) {
          return {
            ok: false,
            status: 409,
            error: "bios_mismatch",
            message: "Arcade BIOS ZIP SHA-256 does not match room",
            extra: {
              expected_bios_sha256: room.biosSha256,
              bios_name: room.biosName,
              title: room.title,
              system: room.system,
              engine: room.engine,
              orientation: room.orientation,
            },
          };
        }
      }
      baseRomVerified = true;
      patchSynced = true;
    } else {
      // Modded room: allow join if guest already has exact patched ROM SHA-256,
      // OR owns the matching clean base ROM SHA-256 (to opt-in download patch in Waiting Room).
      if (suppliedRom && suppliedRom === room.romSha256) {
        baseRomVerified = true;
        patchSynced = true;
      } else if (
        (suppliedBase && suppliedBase === room.baseRomSha256) ||
        (suppliedRom && suppliedRom === room.baseRomSha256)
      ) {
        baseRomVerified = true;
        patchSynced = false;
      } else {
        return {
          ok: false,
          status: 409,
          error: "rom_mismatch",
          message: "Clean base ROM SHA-256 does not match modded room",
          extra: {
            expected_rom_sha256: room.romSha256,
            expected_base_rom_sha256: room.baseRomSha256,
            is_modded: true,
            patch: this._formatPatchMeta(room),
            title: room.title,
            system: room.system,
            engine: room.engine,
          },
        };
      }
    }

    // Leave any previous room this player was in.
    const prevRoomId = this.roomByPlayerId.get(player.player_id);
    if (prevRoomId && prevRoomId !== room.id) {
      this.leaveRoom(player, prevRoomId);
    }

    room.slots.push({
      slot: 1,
      playerId: player.player_id,
      ready: false,
      baseRomVerified,
      patchSynced,
    });
    room.updatedAt = Date.now();
    this.roomByPlayerId.set(player.player_id, room.id);

    return { ok: true, room: this._formatRoomDetail(room, player.player_id) };
  }

  uploadRoomPatch(hostPlayer, idOrCode, rawBuf) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    if (room.hostId !== hostPlayer.player_id) {
      return { ok: false, status: 403, error: "not_host", message: "Only the room host can stage a patch" };
    }
    if (!room.isModded || !room.patch) {
      return { ok: false, status: 400, error: "not_modded_room", message: "Classic rooms do not accept patches" };
    }
    if (room.state !== "waiting") {
      return { ok: false, status: 409, error: "room_not_waiting", message: "Patch relay only allowed while waiting" };
    }
    if (!Buffer.isBuffer(rawBuf) || rawBuf.length === 0) {
      return { ok: false, status: 400, error: "invalid_patch", message: "Empty patch payload" };
    }
    if (rawBuf.length > this.config.maxPatchBytes) {
      return {
        ok: false,
        status: 413,
        error: "patch_too_large",
        message: `Patch exceeds maximum allowed size (${this.config.maxPatchBytes} bytes)`,
      };
    }

    const v = validatePatchBuffer(rawBuf);
    if (!v.ok) {
      return {
        ok: false,
        status: v.error === "patch_too_large" ? 413 : 400,
        error: v.error,
        message: v.message,
      };
    }
    if (
      v.format !== room.patch.format ||
      rawBuf.length !== room.patch.size ||
      v.sha256 !== room.patch.sha256
    ) {
      return {
        ok: false,
        status: 400,
        error: "patch_hash_mismatch",
        message: "Uploaded patch does not match room patch metadata (format/size/sha256)",
      };
    }

    // Store strictly in RAM for ephemeral active-room relay only (never persisted to disk).
    this._clearEphemeralPatch(room);
    room.ephemeralPatchBuf = Buffer.from(rawBuf);
    room.updatedAt = Date.now();
    return { ok: true, room: this._formatRoomDetail(room, hostPlayer.player_id) };
  }

  getRoomPatch(guestPlayer, idOrCode) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    if (!room.isModded || !room.patch) {
      return { ok: false, status: 404, error: "patch_not_available", message: "Room has no patch" };
    }
    const slotEntry = room.slots.find((s) => s.playerId === guestPlayer.player_id);
    if (!slotEntry) {
      return { ok: false, status: 403, error: "not_in_room", message: "Join the room with matching base ROM first" };
    }
    if (!slotEntry.baseRomVerified) {
      return { ok: false, status: 403, error: "base_rom_unverified", message: "Matching base ROM SHA-256 required" };
    }
    if (!room.ephemeralPatchBuf) {
      return {
        ok: false,
        status: 404,
        error: "patch_not_available",
        message: "Host patch is not staged for ephemeral relay",
      };
    }
    room.updatedAt = Date.now();
    return { ok: true, buffer: room.ephemeralPatchBuf, patch: room.patch };
  }

  confirmGuestPatch(guestPlayer, idOrCode, patchedRomSha256) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    const slotEntry = room.slots.find((s) => s.playerId === guestPlayer.player_id);
    if (!slotEntry) {
      return { ok: false, status: 403, error: "not_in_room", message: "You are not a member of this room" };
    }
    if (!isHexOfBytes(patchedRomSha256, 32)) {
      return {
        ok: false,
        status: 400,
        error: "invalid_rom_sha256",
        message: "rom_sha256 must be a 64-character hex SHA-256 digest",
      };
    }
    if (patchedRomSha256.toLowerCase() !== room.romSha256) {
      return {
        ok: false,
        status: 409,
        error: "rom_mismatch",
        message: "Patched ROM SHA-256 does not match room",
      };
    }
    slotEntry.patchSynced = true;
    // Ephemeral single transfer complete: immediately purge patch bytes from RAM.
    this._clearEphemeralPatch(room);
    room.updatedAt = Date.now();
    return { ok: true, room: this._formatRoomDetail(room, guestPlayer.player_id) };
  }

  setReady(player, idOrCode, readyValue = null, romSha256 = null) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    const slotEntry = room.slots.find((s) => s.playerId === player.player_id);
    if (!slotEntry) {
      return { ok: false, status: 403, error: "not_in_room", message: "You are not a member of this room" };
    }
    if (room.state === "in_game") {
      return { ok: false, status: 409, error: "already_in_game", message: "Match already started" };
    }

    const nextReady = typeof readyValue === "boolean" ? readyValue : !slotEntry.ready;
    if (room.isModded && nextReady && !slotEntry.patchSynced) {
      if (isHexOfBytes(romSha256, 32) && romSha256.toLowerCase() === room.romSha256) {
        slotEntry.patchSynced = true;
        this._clearEphemeralPatch(room);
      } else {
        return {
          ok: false,
          status: 409,
          error: "patch_required",
          message: "Download and verify host patch before readying up",
        };
      }
    }
    slotEntry.ready = nextReady;
    room.updatedAt = Date.now();

    if (!nextReady && room.state === "launching") {
      this._cancelLaunch(room, "unready");
      room.state = "waiting";
    }

    // When both P1 & P2 are present and Ready (and patch-synced if modded), issue UDP relay session tokens!
    if (
      room.state === "waiting" &&
      room.slots.length === 2 &&
      room.slots.every((s) => s.ready && s.patchSynced)
    ) {
      this._clearEphemeralPatch(room);
      let sessionId = randomUInt32NonZero();
      while (this.roomBySessionId.has(sessionId) || this.relay.getSession(sessionId)) {
        sessionId = randomUInt32NonZero();
      }
      const p1Token = randomHex(16); // 128-bit UDP session token for P1
      const p2Token = randomHex(16); // 128-bit UDP session token for P2
      const p1Slot = room.slots.find((s) => s.slot === 0);
      const p2Slot = room.slots.find((s) => s.slot === 1);

      const session = this.relay.createSession({
        sessionId,
        roomId: room.id,
        inputBytes: room.inputBytes,
        p1PlayerId: p1Slot.playerId,
        p2PlayerId: p2Slot.playerId,
        p1TokenHex: p1Token,
        p2TokenHex: p2Token,
        launchTtlMs: this.config.launchTtlMs,
        idleTimeoutMs: this.config.sessionIdleTimeoutMs,
      });

      room.launch = {
        sessionId,
        tokensBySlot: { 0: p1Token, 1: p2Token },
        expiresAt: session.launchExpiresAt,
      };
      room.state = "launching";
      this.roomBySessionId.set(sessionId, room.id);
    }

    return { ok: true, room: this._formatRoomDetail(room, player.player_id) };
  }

  kickPlayer(hostPlayer, idOrCode, { playerId = null, slot = null } = {}) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    if (room.hostId !== hostPlayer.player_id) {
      return { ok: false, status: 403, error: "not_host", message: "Only the room host can kick players" };
    }

    let targetSlot = null;
    if (playerId) {
      targetSlot = room.slots.find((s) => s.playerId === playerId);
    } else if (slot !== null && slot !== undefined) {
      targetSlot = room.slots.find((s) => s.slot === Number(slot));
    } else {
      // Default to kicking the guest (slot 1) if only 1 guest is present.
      targetSlot = room.slots.find((s) => s.slot !== 0);
    }

    if (!targetSlot) {
      return { ok: false, status: 404, error: "player_not_in_room", message: "No matching player to kick" };
    }
    if (targetSlot.playerId === room.hostId) {
      return { ok: false, status: 400, error: "cannot_kick_host", message: "Host cannot kick themselves" };
    }

    room.slots = room.slots.filter((s) => s.playerId !== targetSlot.playerId);
    room.kickedIds.add(targetSlot.playerId);
    if (this.roomByPlayerId.get(targetSlot.playerId) === room.id) {
      this.roomByPlayerId.delete(targetSlot.playerId);
    }

    this._cancelLaunch(room, "kicked");
    room.state = "waiting";
    for (const s of room.slots) s.ready = false;
    room.updatedAt = Date.now();

    return {
      ok: true,
      kicked_player_id: targetSlot.playerId,
      room: this._formatRoomDetail(room, hostPlayer.player_id),
    };
  }

  leaveRoom(player, idOrCode) {
    const room = this._resolveRoom(idOrCode);
    if (!room || room.state === "closed") {
      return { ok: false, status: 404, error: "room_not_found", message: "Room not found" };
    }
    const inRoom = room.slots.some((s) => s.playerId === player.player_id);
    if (!inRoom) {
      return { ok: false, status: 403, error: "not_in_room", message: "You are not a member of this room" };
    }

    if (room.hostId === player.player_id) {
      this._closeRoom(room, "host_left");
      return { ok: true, closed: true, room_id: room.id };
    }

    // Guest leaves: host stays in waiting room, ready reset, pending launch cancelled.
    room.slots = room.slots.filter((s) => s.playerId !== player.player_id);
    if (this.roomByPlayerId.get(player.player_id) === room.id) {
      this.roomByPlayerId.delete(player.player_id);
    }
    this._cancelLaunch(room, "guest_left");
    room.state = "waiting";
    for (const s of room.slots) s.ready = false;
    room.updatedAt = Date.now();
    return { ok: true, closed: false, room_id: room.id };
  }

  handleBlockCreated(blockerId, blockedId) {
    const blockerRoomId = this.roomByPlayerId.get(blockerId);
    if (!blockerRoomId) return;
    const room = this.roomsById.get(blockerRoomId);
    if (!room || room.state === "closed") return;
    const blockedInRoom = room.slots.some((s) => s.playerId === blockedId);
    if (!blockedInRoom) return;

    if (room.hostId === blockerId) {
      // Host blocked their guest -> kick immediately.
      this.kickPlayer({ player_id: blockerId }, room.id, { playerId: blockedId });
    } else {
      // Guest blocked host -> guest leaves room.
      this.leaveRoom({ player_id: blockerId }, room.id);
    }
  }

  handlePlayerBanned(playerId) {
    const roomId = this.roomByPlayerId.get(playerId);
    if (!roomId) return;
    this.leaveRoom({ player_id: playerId }, roomId);
  }

  handleSessionPaired(session) {
    const roomId = this.roomBySessionId.get(session.sessionId);
    if (!roomId) return;
    const room = this.roomsById.get(roomId);
    if (!room || room.state === "closed") return;
    room.state = "in_game";
    room.updatedAt = Date.now();
  }

  handleSessionClosed(session, reason) {
    const roomId = this.roomBySessionId.get(session.sessionId);
    this.roomBySessionId.delete(session.sessionId);
    if (!roomId) return;
    const room = this.roomsById.get(roomId);
    if (!room || room.state === "closed") return;
    this._closeRoom(room, reason);
  }

  getPlayerActivity(playerId) {
    const roomId = this.roomByPlayerId.get(playerId);
    if (!roomId) return null;
    const room = this.roomsById.get(roomId);
    if (!room || room.state === "closed") return null;
    return {
      state: room.state === "in_game" ? "in_game" : "in_lobby",
      room_id: room.id,
      room_code: room.visibility === "public" ? room.code : null,
      title: room.title,
      system: room.system,
      engine: room.engine,
    };
  }

  pruneExpired(now = Date.now()) {
    let reaped = 0;
    for (const room of [...this.roomsById.values()]) {
      if (room.state === "waiting" && now - room.updatedAt > this.config.roomTtlMs) {
        this._closeRoom(room, "room_idle_timeout");
        reaped++;
      } else if (room.state === "launching" && room.launch && now > room.launch.expiresAt) {
        this._closeRoom(room, "launch_timeout");
        reaped++;
      }
    }
    return reaped;
  }

  getStats() {
    let publicCount = 0;
    let privateCount = 0;
    let inGameCount = 0;
    for (const r of this.roomsById.values()) {
      if (r.visibility === "public") publicCount++;
      else privateCount++;
      if (r.state === "in_game") inGameCount++;
    }
    return {
      total_rooms: this.roomsById.size,
      public_rooms: publicCount,
      private_rooms: privateCount,
      in_game_rooms: inGameCount,
    };
  }
}
