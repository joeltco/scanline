import assert from "node:assert/strict";
import crypto from "node:crypto";
import test from "node:test";
import { ROOM_CODE_ALPHABET, validateSystemEngine } from "../src/config.mjs";
import { generateRoomCode, verifyUdpAuthTag } from "../src/crypto.mjs";
import { checkProfanity, validateGamerTag, validateRoomTitle } from "../src/profanity.mjs";
import { FixedWindowRateLimiter, TokenBucketRateLimiter } from "../src/ratelimit.mjs";
import {
  ARCADE_PAD_BITS,
  CMD_FLAGS,
  GENESIS_PAD_BITS,
  PKT_16BIT_INPUT_LEN,
  PKT_ARCADE_INPUT_LEN,
  PKT_ARCADE_INPUT_PAYLOAD_LEN,
  PKT_GENESIS_INPUT_LEN,
  PKT_GENESIS_INPUT_PAYLOAD_LEN,
  PKT_HEADER_LEN,
  PKT_SNES_INPUT_LEN,
  PKT_SNES_INPUT_PAYLOAD_LEN,
  PKT_STANDARD_LEN,
  PKT_TYPE,
  SLOT_P1,
  decodeArcadeInputs,
  decodeGenesisInputs,
  decodePacket,
  decodeSnesInputs,
  encodeArcadeInputs,
  encodeGenesisInputs,
  encodePacket,
  encodeSnesInputs,
} from "../src/udp_relay.mjs";

test("UDP binary packet codec matches 30-byte big-endian sl_net_pkt_t layout and auth_tag", () => {
  const token = crypto.randomBytes(16);
  const wrongToken = crypto.randomBytes(16);
  const inputs = Buffer.from([0x80, 0x81, 0x00, 0x40, 0x08, 0x04, 0x02, 0x01]);

  const pkt = encodePacket({
    type: PKT_TYPE.INPUT,
    slot: SLOT_P1,
    sessionId: 0x12345678,
    frame: 420,
    ackFrame: 418,
    count: 8,
    cmd: CMD_FLAGS.PAUSE,
    payload: inputs,
    tokenBuf: token,
  });

  assert.equal(pkt.length, PKT_STANDARD_LEN);
  assert.equal(pkt[0], 0x53); // 'S'
  assert.equal(pkt[1], 0x4c); // 'L'
  assert.equal(pkt[2], (1 << 4) | PKT_TYPE.INPUT);
  assert.equal(pkt[3], SLOT_P1);
  assert.equal(pkt.readUInt32BE(4), 0x12345678);
  assert.equal(pkt.readUInt32BE(12), 420);
  assert.equal(pkt.readUInt32BE(16), 418);
  assert.equal(pkt[20], 8);
  assert.equal(pkt[21], CMD_FLAGS.PAUSE);
  assert.deepEqual(pkt.subarray(PKT_HEADER_LEN), inputs);

  assert.equal(verifyUdpAuthTag(token, pkt), true);
  assert.equal(verifyUdpAuthTag(wrongToken, pkt), false);

  // Flipping a single input bit must invalidate auth_tag.
  const tampered = Buffer.from(pkt);
  tampered[PKT_HEADER_LEN] ^= 0x01;
  assert.equal(verifyUdpAuthTag(token, tampered), false);

  const decoded = decodePacket(pkt);
  assert.ok(decoded);
  assert.equal(decoded.version, 1);
  assert.equal(decoded.type, PKT_TYPE.INPUT);
  assert.equal(decoded.slot, SLOT_P1);
  assert.equal(decoded.sessionId, 0x12345678);
  assert.equal(decoded.frame, 420);
  assert.equal(decoded.ackFrame, 418);
  assert.equal(decoded.count, 8);
  assert.equal(decoded.cmd, CMD_FLAGS.PAUSE);
  assert.deepEqual(decoded.payload, inputs);

  // Bad magic or short buffers decode as null.
  assert.equal(decodePacket(Buffer.alloc(10)), null);
  const badMagic = Buffer.from(pkt);
  badMagic[0] = 0x00;
  assert.equal(decodePacket(badMagic), null);
});

test("Room code generator produces crisp 4-char unambiguous codes avoiding 0/O/1/I", () => {
  for (let i = 0; i < 200; i++) {
    const code = generateRoomCode();
    assert.equal(code.length, 4);
    assert.ok(!/[0O1I]/.test(code), `Ambiguous char in ${code}`);
    for (const ch of code) {
      assert.ok(ROOM_CODE_ALPHABET.includes(ch));
    }
  }
});

test("Gamer tag validator & profanity filter catch evasion without false positives", () => {
  // Valid arcade tags
  for (const good of ["JOEL", "CRT_KID", "RETRO84", "PVM-240P", "CLASSIC", "PASS_PAD", "CONTRA_P1"]) {
    const r = validateGamerTag(good);
    assert.equal(r.ok, true, `Expected ${good} to pass, got ${JSON.stringify(r)}`);
  }

  // Length / character rejections
  assert.equal(validateGamerTag("AB").ok, false);
  assert.equal(validateGamerTag("ABCDEFGHIJKLM").ok, false);
  assert.equal(validateGamerTag("BAD TAG").ok, false);
  assert.equal(validateGamerTag("BAD$TAG").ok, false);
  assert.equal(validateGamerTag("___").ok, false);

  // Reserved tags
  assert.equal(validateGamerTag("ADMIN").error, "reserved_tag");
  assert.equal(validateGamerTag("SCANLINE").error, "reserved_tag");

  // Profanity & leetspeak / separator evasion
  for (const bad of ["FUCKER", "F_U_C_K", "SH1T_HEAD", "B1TCH", "A55H0LE", "N1GGER", "ASS"]) {
    const r = validateGamerTag(bad);
    assert.equal(r.ok, false, `Expected ${bad} to be rejected`);
    assert.equal(r.error, "profanity_rejected");
  }

  // Normal NES game titles pass room title validation
  assert.equal(validateRoomTitle("Super Mario Bros. 3 (USA)").ok, true);
  assert.equal(validateRoomTitle("Contra").ok, true);
  assert.equal(validateRoomTitle("Classic Bubble Bobble").ok, true);
  assert.equal(validateRoomTitle("Bullshit Room").ok, false);
  assert.equal(checkProfanity("CONTRA").ok, true);
});

test("SNES 16-bit UDP packet codec (38 bytes, CMD_FLAGS.INPUT_16BIT) stays 100% compatible with 30-byte NES", () => {
  const token = crypto.randomBytes(16);
  const words = [0x8080, 0x4040, 0x1000, 0x0820, 0x0410, 0x0200, 0x0100, 0xc0f0];
  const payload = encodeSnesInputs(words);
  assert.equal(payload.length, PKT_SNES_INPUT_PAYLOAD_LEN);

  const pkt = encodePacket({
    type: PKT_TYPE.INPUT,
    slot: SLOT_P1,
    sessionId: 0x0badc0de,
    frame: 1200,
    ackFrame: 1198,
    count: 8,
    cmd: CMD_FLAGS.INPUT_16BIT,
    payload,
    tokenBuf: token,
  });

  assert.equal(pkt.length, PKT_SNES_INPUT_LEN);
  assert.equal(verifyUdpAuthTag(token, pkt), true);

  // Flipping byte in the upper half of the 16-byte SNES payload invalidates auth_tag.
  const tampered = Buffer.from(pkt);
  tampered[PKT_HEADER_LEN + 15] ^= 0x10;
  assert.equal(verifyUdpAuthTag(token, tampered), false);

  const decoded = decodePacket(pkt);
  assert.ok(decoded);
  assert.equal(decoded.inputBytes, 2);
  assert.equal(decoded.count, 8);
  assert.equal(decoded.cmd & CMD_FLAGS.INPUT_16BIT, CMD_FLAGS.INPUT_16BIT);
  assert.deepEqual(decodeSnesInputs(decoded.payload, decoded.count), words);

  // Truncated 16-bit INPUT packet (count=6 needs 12 bytes, only 8 supplied) must be rejected.
  const truncated = encodePacket({
    type: PKT_TYPE.INPUT,
    slot: SLOT_P1,
    sessionId: 0x0badc0de,
    frame: 1201,
    ackFrame: 1200,
    count: 6,
    cmd: CMD_FLAGS.INPUT_16BIT,
    payload: Buffer.alloc(8, 0),
    tokenBuf: token,
  });
  assert.equal(decodePacket(truncated), null);
});

test("Genesis 6-button 16-bit UDP packet codec (38 bytes, CMD_FLAGS.INPUT_16BIT) preserves all 12 bits", () => {
  const token = crypto.randomBytes(16);
  const all12 =
    GENESIS_PAD_BITS.UP |
    GENESIS_PAD_BITS.DOWN |
    GENESIS_PAD_BITS.LEFT |
    GENESIS_PAD_BITS.RIGHT |
    GENESIS_PAD_BITS.B |
    GENESIS_PAD_BITS.C |
    GENESIS_PAD_BITS.A |
    GENESIS_PAD_BITS.START |
    GENESIS_PAD_BITS.Z |
    GENESIS_PAD_BITS.Y |
    GENESIS_PAD_BITS.X |
    GENESIS_PAD_BITS.MODE;
  assert.equal(all12, 0x0fff);

  const words = [
    GENESIS_PAD_BITS.RIGHT | GENESIS_PAD_BITS.B | GENESIS_PAD_BITS.C,
    GENESIS_PAD_BITS.UP | GENESIS_PAD_BITS.A,
    GENESIS_PAD_BITS.DOWN | GENESIS_PAD_BITS.START,
    GENESIS_PAD_BITS.LEFT | GENESIS_PAD_BITS.X | GENESIS_PAD_BITS.Y | GENESIS_PAD_BITS.Z,
    GENESIS_PAD_BITS.MODE,
    all12,
    0x0000,
    GENESIS_PAD_BITS.C | GENESIS_PAD_BITS.Z,
  ];
  const payload = encodeGenesisInputs(words);
  assert.equal(payload.length, PKT_GENESIS_INPUT_PAYLOAD_LEN);

  const pkt = encodePacket({
    type: PKT_TYPE.INPUT,
    slot: SLOT_P1,
    sessionId: 0x05e6a16b,
    frame: 600,
    ackFrame: 598,
    count: 8,
    cmd: CMD_FLAGS.INPUT_16BIT,
    payload,
    tokenBuf: token,
  });

  assert.equal(pkt.length, PKT_GENESIS_INPUT_LEN);
  assert.equal(pkt.length, PKT_16BIT_INPUT_LEN);
  assert.equal(verifyUdpAuthTag(token, pkt), true);

  const decoded = decodePacket(pkt);
  assert.ok(decoded);
  assert.equal(decoded.inputBytes, 2);
  assert.equal(decoded.count, 8);
  assert.equal(decoded.cmd & CMD_FLAGS.INPUT_16BIT, CMD_FLAGS.INPUT_16BIT);
  assert.deepEqual(decodeGenesisInputs(decoded.payload, decoded.count), words);
});

test("Arcade & TATE 12-bit UDP packet codec (38 bytes, CMD_FLAGS.INPUT_16BIT) preserves UP..START (0x0FFF)", () => {
  const token = crypto.randomBytes(16);
  const all12 =
    ARCADE_PAD_BITS.UP |
    ARCADE_PAD_BITS.DOWN |
    ARCADE_PAD_BITS.LEFT |
    ARCADE_PAD_BITS.RIGHT |
    ARCADE_PAD_BITS.B1 |
    ARCADE_PAD_BITS.B2 |
    ARCADE_PAD_BITS.B3 |
    ARCADE_PAD_BITS.B4 |
    ARCADE_PAD_BITS.B5 |
    ARCADE_PAD_BITS.B6 |
    ARCADE_PAD_BITS.COIN |
    ARCADE_PAD_BITS.START;
  assert.equal(all12, 0x0fff);

  const words = [
    ARCADE_PAD_BITS.RIGHT | ARCADE_PAD_BITS.B1 | ARCADE_PAD_BITS.B4,
    ARCADE_PAD_BITS.DOWN | ARCADE_PAD_BITS.B2 | ARCADE_PAD_BITS.B5,
    ARCADE_PAD_BITS.LEFT | ARCADE_PAD_BITS.B3 | ARCADE_PAD_BITS.B6,
    ARCADE_PAD_BITS.UP | ARCADE_PAD_BITS.COIN,
    ARCADE_PAD_BITS.START,
    all12,
    0x0000,
    ARCADE_PAD_BITS.B1 | ARCADE_PAD_BITS.B2 | ARCADE_PAD_BITS.START,
  ];
  const payload = encodeArcadeInputs(words);
  assert.equal(payload.length, PKT_ARCADE_INPUT_PAYLOAD_LEN);

  const pkt = encodePacket({
    type: PKT_TYPE.INPUT,
    slot: SLOT_P1,
    sessionId: 0x0a2cade1,
    frame: 900,
    ackFrame: 898,
    count: 8,
    cmd: CMD_FLAGS.INPUT_16BIT,
    payload,
    tokenBuf: token,
  });

  assert.equal(pkt.length, PKT_ARCADE_INPUT_LEN);
  assert.equal(pkt.length, PKT_16BIT_INPUT_LEN);
  assert.equal(verifyUdpAuthTag(token, pkt), true);

  const decoded = decodePacket(pkt);
  assert.ok(decoded);
  assert.equal(decoded.inputBytes, 2);
  assert.equal(decoded.count, 8);
  assert.equal(decoded.cmd & CMD_FLAGS.INPUT_16BIT, CMD_FLAGS.INPUT_16BIT);
  assert.deepEqual(decodeArcadeInputs(decoded.payload, decoded.count), words);
});

test("Engine allowlist strictly restricts to Scanline wired-in emulators (NES, SNES, Genesis & 5 Arcade/TATE cores across 9 slots)", () => {
  assert.equal(validateSystemEngine("nes", "fceugx").ok, true);
  assert.equal(validateSystemEngine("nes", "fceugx").inputBytes, 1);
  assert.equal(validateSystemEngine("fds", "fceugx").ok, true);

  // SNES via wired-in SNES9XGX is active (2-byte 16-bit inputs)
  const snes = validateSystemEngine("snes", "snes9xgx");
  assert.equal(snes.ok, true);
  assert.equal(snes.system, "snes");
  assert.equal(snes.engine, "snes9xgx");
  assert.equal(snes.inputBytes, 2);

  // Genesis via wired-in Genesis Plus GX (genplus-gx) is active (2-byte 16-bit 6-button inputs)
  const gen = validateSystemEngine("genesis", "genplus-gx");
  assert.equal(gen.ok, true);
  assert.equal(gen.system, "genesis");
  assert.equal(gen.engine, "genplus-gx");
  assert.equal(gen.inputBytes, 2);

  // All 5 wired-in Horizontal Arcade engines
  for (const eng of [
    "fbalpha2012_cps1",
    "fbalpha2012_cps2",
    "fbalpha2012_neogeo",
    "fbalpha2012",
    "mame2003_plus",
  ]) {
    const r = validateSystemEngine("arcade", eng);
    assert.equal(r.ok, true, `Expected arcade/${eng} allowed`);
    assert.equal(r.system, "arcade");
    assert.equal(r.engine, eng);
    assert.equal(r.inputBytes, 2);
    assert.equal(r.orientation, "horizontal");
  }

  // All 4 wired-in TATE Vertical Arcade engines (9 slots total; Neo Geo is Horizontal-only)
  for (const eng of ["fbalpha2012_cps1", "fbalpha2012_cps2", "fbalpha2012", "mame2003_plus"]) {
    const r = validateSystemEngine("tate", eng);
    assert.equal(r.ok, true, `Expected tate/${eng} allowed`);
    assert.equal(r.system, "tate");
    assert.equal(r.engine, eng);
    assert.equal(r.inputBytes, 2);
    assert.equal(r.orientation, "tate");
  }
  assert.equal(validateSystemEngine("tate", "fbalpha2012_neogeo").error, "unsupported_engine");

  // Other wired-in engines remain inactive until their stage
  const sms = validateSystemEngine("sms", "genplus-gx");
  assert.equal(sms.ok, false);
  assert.equal(sms.error, "engine_not_enabled");
  assert.equal(validateSystemEngine("sms", "genplus-gx", { allowInactive: true }).ok, true);

  // Unwired / mismatched emulators always rejected
  assert.equal(validateSystemEngine("snes", "bsnes").error, "unsupported_engine");
  assert.equal(validateSystemEngine("snes", "fceugx").error, "unsupported_engine");
  assert.equal(validateSystemEngine("genesis", "picodrive").error, "unsupported_engine");
  assert.equal(validateSystemEngine("genesis", "blastem").error, "unsupported_engine");
  assert.equal(validateSystemEngine("genesis", "fceugx").error, "unsupported_engine");
  assert.equal(validateSystemEngine("arcade", "fbneo").error, "unsupported_engine");
  assert.equal(validateSystemEngine("arcade", "mame2010").error, "unsupported_engine");
  assert.equal(validateSystemEngine("arcade", "mame2003").error, "unsupported_engine");
  assert.equal(validateSystemEngine("tate", "fbneo").error, "unsupported_engine");
  assert.equal(validateSystemEngine("nes", "unknown_emu").error, "unsupported_engine");
});

test("Rate limiters enforce windows and token bursts", () => {
  const fw = new FixedWindowRateLimiter(1000, 3);
  assert.equal(fw.allow("ip1", 100).allowed, true);
  assert.equal(fw.allow("ip1", 200).allowed, true);
  assert.equal(fw.allow("ip1", 300).allowed, true);
  assert.equal(fw.allow("ip1", 400).allowed, false);
  assert.equal(fw.allow("ip1", 1200).allowed, true);

  const tb = new TokenBucketRateLimiter(10, 2);
  assert.equal(tb.allow("p1", 0), true);
  assert.equal(tb.allow("p1", 0), true);
  assert.equal(tb.allow("p1", 0), false);
  assert.equal(tb.allow("p1", 150), true);
});
