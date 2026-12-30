import dgram from "node:dgram";
import { stampUdpAuthTag, verifyUdpAuthTag } from "./crypto.mjs";
import { TokenBucketRateLimiter } from "./ratelimit.mjs";

// Exact compact big-endian binary UDP packet format (matches NETPLAY_BLUEPRINT.md sl_net_pkt_t).
// Standard NES packet is 30 bytes (22B header + 8B payload = 8x 1-byte NES frames).
// Standard 16-bit input packet (SNES 12-button, Genesis 6-button, and Arcade/TATE 12-bit controls)
// is 38 bytes (22B header + 16B payload = 8x 2-byte BE u16 frames, flagged by CMD_FLAGS.INPUT_16BIT = 0x10;
// 100% backwards-compatible with 30B NES packets).
// ROLLBACK_SYNC may carry up to 1200B payload.
//
// Offset  Size  Field
// 0       2     magic ('S','L' = 0x53, 0x4C)
// 2       1     ver_type: hi4 = version (1), lo4 = packet type (1..7)
// 3       1     slot: 0 = P1, 1 = P2, 0xFF = relay/server
// 4       4     session_id (uint32 BE)
// 8       4     auth_tag (uint32 BE = truncated HMAC-SHA256(udp_token, pkt_with_tag_zeroed)[0..3])
// 12      4     frame (uint32 BE)
// 16      4     ack_frame (uint32 BE)
// 20      1     count (uint8: valid inputs 0..8, or chunk index for ROLLBACK_SYNC)
// 21      1     cmd (uint8 bitflags; bit4 0x10 = 16-bit/2-byte-per-player SNES/Genesis/Arcade inputs)
// 22..N   8..1200 payload (8B NES inputs[8] | 16B 16-bit BE u16 inputs[8] | 8B ping ts | <=1200B sync)

export const UDP_MAGIC_0 = 0x53; // 'S'
export const UDP_MAGIC_1 = 0x4c; // 'L'
export const UDP_VERSION = 1;

export const PKT_HEADER_LEN = 22;
export const PKT_STANDARD_LEN = 30;
export const PKT_16BIT_INPUT_PAYLOAD_LEN = 16;
export const PKT_16BIT_INPUT_LEN = PKT_HEADER_LEN + PKT_16BIT_INPUT_PAYLOAD_LEN;
export const PKT_SNES_INPUT_PAYLOAD_LEN = PKT_16BIT_INPUT_PAYLOAD_LEN;
export const PKT_SNES_INPUT_LEN = PKT_16BIT_INPUT_LEN;
export const PKT_GENESIS_INPUT_PAYLOAD_LEN = PKT_16BIT_INPUT_PAYLOAD_LEN;
export const PKT_GENESIS_INPUT_LEN = PKT_16BIT_INPUT_LEN;
export const PKT_ARCADE_INPUT_PAYLOAD_LEN = PKT_16BIT_INPUT_PAYLOAD_LEN;
export const PKT_ARCADE_INPUT_LEN = PKT_16BIT_INPUT_LEN;
export const PKT_MAX_INPUT_WINDOW = 8;
export const PKT_MAX_PAYLOAD_LEN = 1200;
export const PKT_MAX_LEN = PKT_HEADER_LEN + PKT_MAX_PAYLOAD_LEN;

export const SLOT_P1 = 0;
export const SLOT_P2 = 1;
export const SLOT_SERVER = 0xff;

export const PKT_TYPE = Object.freeze({
  HELLO: 0x01,
  PING: 0x02,
  PONG: 0x03,
  INPUT: 0x04,
  ROLLBACK_SYNC: 0x05,
  PAUSE: 0x06,
  BYE: 0x07,
});

export const CMD_FLAGS = Object.freeze({
  PAUSE: 0x01, // On PAUSE/INPUT: paused state; on PING/PONG: 0=relay RTT echo, 1=peer-to-peer ping
  PING_PEER: 0x01,
  RESET: 0x02,
  FDS_FLIP: 0x04,
  LEAVE: 0x08,
  INPUT_16BIT: 0x10, // On INPUT: payload carries 2-byte big-endian u16 inputs per frame (SNES/Genesis/Arcade)
});

// Genesis 6-button controller bitmask (matches Genesis Plus GX core/input_hw/input.h INPUT_*).
// Bits 15..12 (0xF000) reserved (0).
export const GENESIS_PAD_BITS = Object.freeze({
  UP: 0x0001,
  DOWN: 0x0002,
  LEFT: 0x0004,
  RIGHT: 0x0008,
  B: 0x0010,
  C: 0x0020,
  A: 0x0040,
  START: 0x0080,
  Z: 0x0100,
  Y: 0x0200,
  X: 0x0400,
  MODE: 0x0800,
});

// Arcade & TATE 12-bit controller bitmask (6-button fighter / shmup + COIN/START).
// Carried inside the 38-byte SL_CMD_INPUT_16BIT (0x10) big-endian u16 window.
// Bits 15..12 (0xF000) reserved (0).
export const ARCADE_PAD_BITS = Object.freeze({
  UP: 0x0001, // Bit 0
  DOWN: 0x0002, // Bit 1
  LEFT: 0x0004, // Bit 2
  RIGHT: 0x0008, // Bit 3
  B1: 0x0010, // Bit 4  (LP / Shot / NeoGeo A)
  B2: 0x0020, // Bit 5  (MP / Bomb / NeoGeo B)
  B3: 0x0040, // Bit 6  (HP / NeoGeo C)
  B4: 0x0080, // Bit 7  (LK / NeoGeo D)
  B5: 0x0100, // Bit 8  (MK)
  B6: 0x0200, // Bit 9  (HK)
  COIN: 0x0400, // Bit 10 (Coin / Select)
  START: 0x0800, // Bit 11 (Start)
});

// Encode up to 8 16-bit controller words (SNES SNES_*_MASK or Genesis INPUT_*_MASK)
// into a fixed 16-byte big-endian payload buffer.
export function encode16BitInputs(words) {
  const out = Buffer.alloc(PKT_16BIT_INPUT_PAYLOAD_LEN, 0);
  const n = Math.min(PKT_MAX_INPUT_WINDOW, words ? words.length : 0);
  for (let i = 0; i < n; i++) {
    out.writeUInt16BE(words[i] & 0xffff, i * 2);
  }
  return out;
}

// Decode `count` (1..8) big-endian 16-bit controller words from a packet payload.
export function decode16BitInputs(payload, count = PKT_MAX_INPUT_WINDOW) {
  const n = Math.min(PKT_MAX_INPUT_WINDOW, Math.max(0, count | 0), Math.floor(payload.length / 2));
  const out = new Array(n);
  for (let i = 0; i < n; i++) {
    out[i] = payload.readUInt16BE(i * 2);
  }
  return out;
}

export const encodeSnesInputs = encode16BitInputs;
export const decodeSnesInputs = decode16BitInputs;
export const encodeGenesisInputs = encode16BitInputs;
export const decodeGenesisInputs = decode16BitInputs;
export const encodeArcadeInputs = encode16BitInputs;
export const decodeArcadeInputs = decode16BitInputs;

export function encodePacket({
  type,
  slot = 0,
  sessionId = 0,
  frame = 0,
  ackFrame = 0,
  count = 0,
  cmd = 0,
  payload = null,
  tokenBuf = null,
}) {
  const payBuf = payload
    ? Buffer.isBuffer(payload)
      ? payload
      : Buffer.from(payload)
    : Buffer.alloc(8, 0);
  const bodyLen = Math.max(8, payBuf.length);
  if (bodyLen > PKT_MAX_PAYLOAD_LEN) {
    throw new Error(`UDP payload too large: ${bodyLen} > ${PKT_MAX_PAYLOAD_LEN}`);
  }
  const buf = Buffer.alloc(PKT_HEADER_LEN + bodyLen, 0);
  buf[0] = UDP_MAGIC_0;
  buf[1] = UDP_MAGIC_1;
  buf[2] = ((UDP_VERSION & 0x0f) << 4) | (type & 0x0f);
  buf[3] = slot & 0xff;
  buf.writeUInt32BE(sessionId >>> 0, 4);
  // Bytes 8..11 reserved for auth_tag (zeroed until stamped).
  buf.writeUInt32BE(frame >>> 0, 12);
  buf.writeUInt32BE(ackFrame >>> 0, 16);
  buf[20] = count & 0xff;
  buf[21] = cmd & 0xff;
  payBuf.copy(buf, PKT_HEADER_LEN);
  if (tokenBuf) {
    stampUdpAuthTag(tokenBuf, buf);
  }
  return buf;
}

export function decodePacket(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < PKT_STANDARD_LEN || buf.length > PKT_MAX_LEN) {
    return null;
  }
  if (buf[0] !== UDP_MAGIC_0 || buf[1] !== UDP_MAGIC_1) {
    return null;
  }
  const version = (buf[2] >>> 4) & 0x0f;
  const type = buf[2] & 0x0f;
  if (version !== UDP_VERSION || type < PKT_TYPE.HELLO || type > PKT_TYPE.BYE) {
    return null;
  }
  const count = buf[20];
  const cmd = buf[21];
  const payload = buf.subarray(PKT_HEADER_LEN);
  const inputBytes =
    type === PKT_TYPE.INPUT && (cmd & CMD_FLAGS.INPUT_16BIT) !== 0 ? 2 : 1;
  if (type === PKT_TYPE.INPUT) {
    if (count > PKT_MAX_INPUT_WINDOW || count * inputBytes > payload.length) {
      return null;
    }
  }
  return {
    version,
    type,
    slot: buf[3],
    sessionId: buf.readUInt32BE(4),
    authTag: buf.readUInt32BE(8),
    frame: buf.readUInt32BE(12),
    ackFrame: buf.readUInt32BE(16),
    count,
    cmd,
    inputBytes,
    payload,
  };
}

export class UdpRelay {
  constructor({ config, store, onSessionPaired = null, onSessionClosed = null }) {
    this.config = config;
    this.store = store;
    this.onSessionPaired = onSessionPaired;
    this.onSessionClosed = onSessionClosed;

    this.socket = null;
    this.boundAddress = null;
    this.sessions = new Map(); // sessionId (u32) -> session object

    this.peerLimiter = new TokenBucketRateLimiter(config.udpMaxPpsPerPeer, config.udpBurstPerPeer);
    this.badIpLimiter = new TokenBucketRateLimiter(config.udpMaxBadPpsPerIp, config.udpMaxBadPpsPerIp);

    this.stats = {
      rxPackets: 0,
      txPackets: 0,
      forwarded: 0,
      pingsEchoed: 0,
      hellosAcked: 0,
      droppedInvalid: 0,
      droppedUnknownSession: 0,
      droppedAuthFailed: 0,
      droppedRateLimited: 0,
      droppedBanned: 0,
    };
  }

  async start() {
    if (this.socket) return this.boundAddress;
    this.socket = dgram.createSocket({ type: "udp4", reuseAddr: true });
    this.socket.on("message", (msg, rinfo) => this._onMessage(msg, rinfo));
    this.socket.on("error", (err) => {
      // Prevent unhandled socket errors from crashing the process; caller can inspect or restart.
      if (this.socket) {
        this.stats.lastSocketError = err.message;
      }
    });
    await new Promise((resolve, reject) => {
      const onError = (err) => reject(err);
      this.socket.once("error", onError);
      this.socket.bind(this.config.udpPort, this.config.udpHost, () => {
        this.socket.removeListener("error", onError);
        this.boundAddress = this.socket.address();
        resolve();
      });
    });
    return this.boundAddress;
  }

  async close() {
    const sock = this.socket;
    this.socket = null;
    this.sessions.clear();
    this.boundAddress = null;
    if (!sock) return;
    await new Promise((resolve) => {
      try {
        sock.close(() => resolve());
      } catch {
        resolve();
      }
    });
  }

  getPort() {
    return this.boundAddress ? this.boundAddress.port : this.config.udpPort;
  }

  createSession({
    sessionId,
    roomId,
    inputBytes = 1,
    p1PlayerId,
    p2PlayerId,
    p1TokenHex,
    p2TokenHex,
    launchTtlMs = this.config.launchTtlMs,
    idleTimeoutMs = this.config.sessionIdleTimeoutMs,
  }) {
    const now = Date.now();
    const session = {
      sessionId: sessionId >>> 0,
      roomId,
      inputBytes: inputBytes === 2 ? 2 : 1,
      createdAt: now,
      launchExpiresAt: now + launchTtlMs,
      idleTimeoutMs,
      lastActivityAt: now,
      paired: false,
      closed: false,
      peers: [
        {
          slot: SLOT_P1,
          playerId: p1PlayerId,
          tokenBuf: Buffer.from(p1TokenHex, "hex"),
          address: null,
          port: null,
          connected: false,
          lastSeen: 0,
          rxCount: 0,
        },
        {
          slot: SLOT_P2,
          playerId: p2PlayerId,
          tokenBuf: Buffer.from(p2TokenHex, "hex"),
          address: null,
          port: null,
          connected: false,
          lastSeen: 0,
          rxCount: 0,
        },
      ],
    };
    this.sessions.set(session.sessionId, session);
    return session;
  }

  getSession(sessionId) {
    return this.sessions.get(sessionId >>> 0) ?? null;
  }

  destroySession(sessionId, reason = "closed", notifyCallback = false) {
    const sid = sessionId >>> 0;
    const session = this.sessions.get(sid);
    if (!session || session.closed) return false;
    session.closed = true;
    this.sessions.delete(sid);
    if (notifyCallback && this.onSessionClosed) {
      this.onSessionClosed(session, reason);
    }
    return true;
  }

  _send(buf, port, address) {
    if (!this.socket || !address || !port) return;
    this.stats.txPackets++;
    this.socket.send(buf, port, address);
  }

  _forwardToPeer(rawMsg, targetPeer) {
    if (!targetPeer || !targetPeer.connected || !targetPeer.address || !targetPeer.port) {
      return false;
    }
    const out = Buffer.from(rawMsg);
    stampUdpAuthTag(targetPeer.tokenBuf, out);
    this._send(out, targetPeer.port, targetPeer.address);
    this.stats.forwarded++;
    return true;
  }

  _onMessage(msg, rinfo) {
    this.stats.rxPackets++;
    const ip = rinfo.address;

    if (this.store && this.store.isBanned({ ip }).banned) {
      this.stats.droppedBanned++;
      return;
    }

    const pkt = decodePacket(msg);
    if (!pkt || (pkt.slot !== SLOT_P1 && pkt.slot !== SLOT_P2)) {
      this.badIpLimiter.allow(ip);
      this.stats.droppedInvalid++;
      return;
    }

    const session = this.sessions.get(pkt.sessionId);
    if (!session || session.closed) {
      this.badIpLimiter.allow(ip);
      this.stats.droppedUnknownSession++;
      return;
    }

    const peer = session.peers[pkt.slot];
    const otherPeer = session.peers[pkt.slot ^ 1];

    const rateKey = `${session.sessionId}:${pkt.slot}`;
    if (!this.peerLimiter.allow(rateKey)) {
      this.stats.droppedRateLimited++;
      return;
    }

    if (!verifyUdpAuthTag(peer.tokenBuf, msg)) {
      this.badIpLimiter.allow(ip);
      this.stats.droppedAuthFailed++;
      return;
    }

    // Authenticated packet: learn/update NAT endpoint.
    const now = Date.now();
    peer.address = rinfo.address;
    peer.port = rinfo.port;
    peer.connected = true;
    peer.lastSeen = now;
    peer.rxCount++;
    session.lastActivityAt = now;

    switch (pkt.type) {
      case PKT_TYPE.HELLO: {
        const mask = (session.peers[0].connected ? 1 : 0) | (session.peers[1].connected ? 2 : 0);
        const ack = encodePacket({
          type: PKT_TYPE.HELLO,
          slot: SLOT_SERVER,
          sessionId: session.sessionId,
          frame: pkt.frame,
          ackFrame: pkt.ackFrame,
          count: 0,
          cmd: mask,
          payload: pkt.payload.subarray(0, 8),
          tokenBuf: peer.tokenBuf,
        });
        this._send(ack, peer.port, peer.address);
        this.stats.hellosAcked++;

        if (mask === 3 && !session.paired) {
          session.paired = true;
          // Immediately notify the already-waiting peer that both peers are now paired.
          const notifyOther = encodePacket({
            type: PKT_TYPE.HELLO,
            slot: SLOT_SERVER,
            sessionId: session.sessionId,
            frame: 0,
            ackFrame: 0,
            count: 0,
            cmd: 3,
            tokenBuf: otherPeer.tokenBuf,
          });
          this._send(notifyOther, otherPeer.port, otherPeer.address);
          if (this.onSessionPaired) {
            this.onSessionPaired(session);
          }
        }
        break;
      }

      case PKT_TYPE.PING: {
        if ((pkt.cmd & CMD_FLAGS.PING_PEER) === 0) {
          // Relay RTT echo: immediately reply with PONG preserving frame + 8B timestamp payload.
          const pong = encodePacket({
            type: PKT_TYPE.PONG,
            slot: SLOT_SERVER,
            sessionId: session.sessionId,
            frame: pkt.frame,
            ackFrame: pkt.ackFrame,
            count: pkt.count,
            cmd: 0,
            payload: pkt.payload.subarray(0, 8),
            tokenBuf: peer.tokenBuf,
          });
          this._send(pong, peer.port, peer.address);
          this.stats.pingsEchoed++;
        } else {
          // Peer-to-peer RTT ping forwarded through relay.
          this._forwardToPeer(msg, otherPeer);
        }
        break;
      }

      case PKT_TYPE.PONG:
      case PKT_TYPE.INPUT:
      case PKT_TYPE.ROLLBACK_SYNC:
      case PKT_TYPE.PAUSE: {
        this._forwardToPeer(msg, otherPeer);
        break;
      }

      case PKT_TYPE.BYE: {
        // Forward clean BYE to opponent, then immediately clean up session & room.
        this._forwardToPeer(msg, otherPeer);
        this.destroySession(session.sessionId, "peer_bye", true);
        break;
      }
    }
  }

  pruneExpired(now = Date.now()) {
    const expired = [];
    for (const session of this.sessions.values()) {
      if (!session.paired && now > session.launchExpiresAt) {
        expired.push([session.sessionId, "launch_timeout"]);
      } else if (session.paired && now - session.lastActivityAt > session.idleTimeoutMs) {
        expired.push([session.sessionId, "idle_timeout"]);
      }
    }
    for (const [sid, reason] of expired) {
      this.destroySession(sid, reason, true);
    }
    this.peerLimiter.prune(60_000, now);
    this.badIpLimiter.prune(60_000, now);
    return expired.length;
  }

  getStats() {
    return {
      ...this.stats,
      active_sessions: this.sessions.size,
      udp_port: this.getPort(),
    };
  }
}
