// Strict IPS & BPS patch validator for ephemeral room relay.
// ZERO patches or ROMs are ever bundled or persisted to disk.
// Strictly enforces size <= 256 KB, valid IPS (PATCH..EOF) or BPS (BPS1 + CRC32),
// and safe basename-only filenames.

import crypto from "node:crypto";

export const MAX_PATCH_BYTES = 256 * 1024; // 256 KB hard cap
export const MAX_PATCH_OUTPUT_BYTES = 8 * 1024 * 1024; // 8 MB NES/SNES sanity cap

// Standard IEEE 802.3 CRC32 table (matches zlib crc32 / BPS spec).
const CRC32_TABLE = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i;
  for (let k = 0; k < 8; k++) {
    c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  }
  CRC32_TABLE[i] = c >>> 0;
}

export function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c = CRC32_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  }
  return (c ^ 0xffffffff) >>> 0;
}

export function sha256Hex(buf) {
  return crypto.createHash("sha256").update(buf).digest("hex");
}

export function sanitizePatchName(raw) {
  if (typeof raw !== "string") {
    return { ok: false, error: "invalid_patch_name", message: "patch.name must be a string" };
  }
  const trimmed = raw.trim();
  if (trimmed.length < 5 || trimmed.length > 64) {
    return {
      ok: false,
      error: "invalid_patch_name",
      message: "patch.name must be 5..64 characters ending in .ips or .bps",
    };
  }
  if (
    trimmed.includes("/") ||
    trimmed.includes("\\") ||
    trimmed.includes("..") ||
    !/^[A-Za-z0-9._ ()-]+$/.test(trimmed)
  ) {
    return {
      ok: false,
      error: "invalid_patch_name",
      message: "patch.name contains disallowed characters or path separators",
    };
  }
  const lower = trimmed.toLowerCase();
  let format = null;
  if (lower.endsWith(".ips")) format = "ips";
  else if (lower.endsWith(".bps")) format = "bps";
  else {
    return {
      ok: false,
      error: "invalid_patch_name",
      message: "patch.name must end with .ips or .bps",
    };
  }
  return { ok: true, name: trimmed, format };
}

export function validateIpsPatch(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 8 || buf.length > MAX_PATCH_BYTES) {
    return { ok: false, error: "invalid_patch", message: "IPS patch size out of range" };
  }
  if (
    buf[0] !== 0x50 || // 'P'
    buf[1] !== 0x41 || // 'A'
    buf[2] !== 0x54 || // 'T'
    buf[3] !== 0x43 || // 'C'
    buf[4] !== 0x48    // 'H'
  ) {
    return { ok: false, error: "invalid_patch", message: "Missing IPS PATCH header" };
  }

  let pos = 5;
  let recordCount = 0;
  let maxEnd = 0;
  let foundEof = false;
  let truncateSize = null;

  while (pos + 3 <= buf.length) {
    const offset = (buf[pos] << 16) | (buf[pos + 1] << 8) | buf[pos + 2];
    pos += 3;

    // 0x454F46 == "EOF"
    if (offset === 0x454f46) {
      const rem = buf.length - pos;
      if (rem === 0) {
        foundEof = true;
        break;
      }
      if (rem === 3) {
        truncateSize = (buf[pos] << 16) | (buf[pos + 1] << 8) | buf[pos + 2];
        if (truncateSize > MAX_PATCH_OUTPUT_BYTES) {
          return { ok: false, error: "invalid_patch", message: "IPS truncate size exceeds limit" };
        }
        pos += 3;
        foundEof = true;
        break;
      }
      return { ok: false, error: "invalid_patch", message: "Trailing garbage after IPS EOF" };
    }

    if (pos + 2 > buf.length) {
      return { ok: false, error: "invalid_patch", message: "Truncated IPS record length" };
    }
    const len = (buf[pos] << 8) | buf[pos + 1];
    pos += 2;

    if (len === 0) {
      // RLE record: 2-byte rleLen + 1 fill byte
      if (pos + 3 > buf.length) {
        return { ok: false, error: "invalid_patch", message: "Truncated IPS RLE record" };
      }
      const rleLen = (buf[pos] << 8) | buf[pos + 1];
      pos += 3;
      if (rleLen === 0) {
        return { ok: false, error: "invalid_patch", message: "Invalid zero-length IPS RLE record" };
      }
      const end = offset + rleLen;
      if (end > MAX_PATCH_OUTPUT_BYTES) {
        return { ok: false, error: "invalid_patch", message: "IPS RLE write exceeds ROM size limit" };
      }
      if (end > maxEnd) maxEnd = end;
    } else {
      if (pos + len > buf.length) {
        return { ok: false, error: "invalid_patch", message: "Truncated IPS literal payload" };
      }
      pos += len;
      const end = offset + len;
      if (end > MAX_PATCH_OUTPUT_BYTES) {
        return { ok: false, error: "invalid_patch", message: "IPS write exceeds ROM size limit" };
      }
      if (end > maxEnd) maxEnd = end;
    }
    recordCount++;
  }

  if (!foundEof || pos !== buf.length) {
    return { ok: false, error: "invalid_patch", message: "IPS patch missing valid EOF terminator" };
  }

  return {
    ok: true,
    format: "ips",
    size: buf.length,
    sha256: sha256Hex(buf),
    recordCount,
    maxEnd,
    truncateSize,
  };
}

function readBpsVarInt(buf, state, limit) {
  let data = 0;
  let shift = 1;
  for (let i = 0; i < 10; i++) {
    if (state.pos >= limit) return null;
    const x = buf[state.pos++];
    data += (x & 0x7f) * shift;
    if (data > Number.MAX_SAFE_INTEGER) return null;
    if (x & 0x80) return data;
    shift *= 128;
    data += shift;
  }
  return null;
}

export function validateBpsPatch(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 16 || buf.length > MAX_PATCH_BYTES) {
    return { ok: false, error: "invalid_patch", message: "BPS patch size out of range" };
  }
  if (
    buf[0] !== 0x42 || // 'B'
    buf[1] !== 0x50 || // 'P'
    buf[2] !== 0x53 || // 'S'
    buf[3] !== 0x31    // '1'
  ) {
    return { ok: false, error: "invalid_patch", message: "Missing BPS1 header" };
  }

  const footerPos = buf.length - 12;
  const sourceCrc32 = buf.readUInt32LE(footerPos);
  const targetCrc32 = buf.readUInt32LE(footerPos + 4);
  const patchCrc32 = buf.readUInt32LE(footerPos + 8);

  const computedPatchCrc = crc32(buf.subarray(0, buf.length - 4));
  if (computedPatchCrc !== patchCrc32) {
    return { ok: false, error: "invalid_patch", message: "BPS patch CRC32 checksum mismatch" };
  }

  const state = { pos: 4 };
  const sourceSize = readBpsVarInt(buf, state, footerPos);
  const targetSize = readBpsVarInt(buf, state, footerPos);
  const metadataSize = readBpsVarInt(buf, state, footerPos);

  if (sourceSize === null || targetSize === null || metadataSize === null) {
    return { ok: false, error: "invalid_patch", message: "Malformed BPS header varints" };
  }
  if (
    sourceSize < 0 ||
    sourceSize > MAX_PATCH_OUTPUT_BYTES ||
    targetSize <= 0 ||
    targetSize > MAX_PATCH_OUTPUT_BYTES ||
    metadataSize < 0 ||
    state.pos + metadataSize > footerPos
  ) {
    return { ok: false, error: "invalid_patch", message: "BPS declared sizes out of safe bounds" };
  }
  state.pos += metadataSize;

  let outOffset = 0;
  let srcRel = 0;
  let dstRel = 0;
  let commandCount = 0;

  while (state.pos < footerPos) {
    const raw = readBpsVarInt(buf, state, footerPos);
    if (raw === null) {
      return { ok: false, error: "invalid_patch", message: "Truncated BPS command" };
    }
    const action = raw & 3;
    const length = Math.floor(raw / 4) + 1;
    if (length <= 0 || outOffset + length > targetSize) {
      return { ok: false, error: "invalid_patch", message: "BPS action writes past target size" };
    }

    if (action === 0) {
      // SourceRead
      if (outOffset + length > sourceSize) {
        return { ok: false, error: "invalid_patch", message: "BPS SourceRead past source size" };
      }
      outOffset += length;
    } else if (action === 1) {
      // TargetRead
      if (state.pos + length > footerPos) {
        return { ok: false, error: "invalid_patch", message: "BPS TargetRead past patch payload" };
      }
      state.pos += length;
      outOffset += length;
    } else if (action === 2) {
      // SourceCopy
      const d = readBpsVarInt(buf, state, footerPos);
      if (d === null) {
        return { ok: false, error: "invalid_patch", message: "Truncated BPS SourceCopy offset" };
      }
      const delta = (d & 1) ? -Math.floor(d / 2) : Math.floor(d / 2);
      srcRel += delta;
      if (srcRel < 0 || srcRel + length > sourceSize) {
        return { ok: false, error: "invalid_patch", message: "BPS SourceCopy out of bounds" };
      }
      srcRel += length;
      outOffset += length;
    } else {
      // TargetCopy
      const d = readBpsVarInt(buf, state, footerPos);
      if (d === null) {
        return { ok: false, error: "invalid_patch", message: "Truncated BPS TargetCopy offset" };
      }
      const delta = (d & 1) ? -Math.floor(d / 2) : Math.floor(d / 2);
      dstRel += delta;
      if (dstRel < 0 || dstRel >= outOffset || dstRel + length > targetSize) {
        return { ok: false, error: "invalid_patch", message: "BPS TargetCopy out of bounds" };
      }
      dstRel += length;
      outOffset += length;
    }
    commandCount++;
  }

  if (state.pos !== footerPos || outOffset !== targetSize) {
    return {
      ok: false,
      error: "invalid_patch",
      message: "BPS output size does not match declared target size",
    };
  }

  return {
    ok: true,
    format: "bps",
    size: buf.length,
    sha256: sha256Hex(buf),
    sourceSize,
    targetSize,
    sourceCrc32,
    targetCrc32,
    patchCrc32,
    commandCount,
  };
}

export function validatePatchBuffer(buf) {
  if (!Buffer.isBuffer(buf) || buf.length === 0) {
    return { ok: false, error: "invalid_patch", message: "Empty patch payload" };
  }
  if (buf.length > MAX_PATCH_BYTES) {
    return {
      ok: false,
      error: "patch_too_large",
      message: `Patch exceeds maximum allowed size (${MAX_PATCH_BYTES} bytes)`,
    };
  }
  if (buf.length >= 5 && buf.subarray(0, 5).toString("ascii") === "PATCH") {
    return validateIpsPatch(buf);
  }
  if (buf.length >= 4 && buf.subarray(0, 4).toString("ascii") === "BPS1") {
    return validateBpsPatch(buf);
  }
  return {
    ok: false,
    error: "invalid_patch",
    message: "Only validated IPS (PATCH..EOF) or BPS (BPS1+CRC32) patches are accepted",
  };
}
