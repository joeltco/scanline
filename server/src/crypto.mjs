import crypto from "node:crypto";
import { ROOM_CODE_ALPHABET, ROOM_CODE_LENGTH } from "./config.mjs";

// RFC 8410 Ed25519 SubjectPublicKeyInfo prefix for a raw 32-byte public key.
const ED25519_SPKI_PREFIX = Buffer.from("302a300506032b6570032100", "hex");
const ZERO4 = Buffer.alloc(4, 0);

export const AUTH_CHALLENGE_PREFIX = "SCANLINE-AUTH-V1:";

export function isHexOfBytes(str, byteLen) {
  return (
    typeof str === "string" &&
    str.length === byteLen * 2 &&
    /^[0-9a-fA-F]+$/.test(str)
  );
}

export function randomHex(byteLen) {
  return crypto.randomBytes(byteLen).toString("hex");
}

export function randomUInt32NonZero() {
  for (;;) {
    const val = crypto.randomBytes(4).readUInt32BE(0);
    if (val !== 0) return val;
  }
}

export function generateRoomCode(isTaken) {
  for (let attempt = 0; attempt < 128; attempt++) {
    const bytes = crypto.randomBytes(ROOM_CODE_LENGTH);
    let code = "";
    for (let i = 0; i < ROOM_CODE_LENGTH; i++) {
      code += ROOM_CODE_ALPHABET[bytes[i] & 31];
    }
    if (!isTaken || !isTaken(code)) {
      return code;
    }
  }
  throw new Error("Unable to allocate unique room code");
}

export function generateEd25519KeyPair() {
  const { publicKey, privateKey } = crypto.generateKeyPairSync("ed25519");
  const spki = publicKey.export({ type: "spki", format: "der" });
  const pubkeyHex = spki.subarray(spki.length - 32).toString("hex");
  return { publicKey, privateKey, pubkeyHex };
}

export function signChallenge(privateKey, challengeHex) {
  const msg = Buffer.from(`${AUTH_CHALLENGE_PREFIX}${challengeHex}`, "utf8");
  return crypto.sign(null, msg, privateKey).toString("hex");
}

export function verifyEd25519Challenge(pubkeyHex, challengeHex, signatureHex) {
  if (!isHexOfBytes(pubkeyHex, 32) || !isHexOfBytes(signatureHex, 64)) {
    return false;
  }
  if (typeof challengeHex !== "string" || challengeHex.length < 16 || challengeHex.length > 128) {
    return false;
  }
  try {
    const rawPub = Buffer.from(pubkeyHex, "hex");
    const spki = Buffer.concat([ED25519_SPKI_PREFIX, rawPub]);
    const keyObj = crypto.createPublicKey({ key: spki, format: "der", type: "spki" });
    const msg = Buffer.from(`${AUTH_CHALLENGE_PREFIX}${challengeHex}`, "utf8");
    const sig = Buffer.from(signatureHex, "hex");
    return crypto.verify(null, msg, keyObj, sig);
  } catch {
    return false;
  }
}

// Compute 4-byte truncated HMAC-SHA256 over a binary sl_net_pkt_t buffer with bytes [8..11] zeroed.
export function computeUdpAuthTagBuf(tokenBuf, packetBuf) {
  const h = crypto.createHmac("sha256", tokenBuf);
  h.update(packetBuf.subarray(0, 8));
  h.update(ZERO4);
  h.update(packetBuf.subarray(12));
  return h.digest().subarray(0, 4);
}

export function verifyUdpAuthTag(tokenBuf, packetBuf) {
  if (packetBuf.length < 22) return false;
  const expected = computeUdpAuthTagBuf(tokenBuf, packetBuf);
  const actual = packetBuf.subarray(8, 12);
  return crypto.timingSafeEqual(expected, actual);
}

export function stampUdpAuthTag(tokenBuf, packetBuf) {
  const tag = computeUdpAuthTagBuf(tokenBuf, packetBuf);
  tag.copy(packetBuf, 8);
  return packetBuf;
}

export function constantTimeEqualStr(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  const ba = Buffer.from(a, "utf8");
  const bb = Buffer.from(b, "utf8");
  if (ba.length !== bb.length) return false;
  return crypto.timingSafeEqual(ba, bb);
}
