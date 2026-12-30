// Built-in profanity & slur filter for gamer tags and room titles.
// Uses leetspeak decoding + separator stripping + repeat collapsing while
// avoiding common Scunthorpe false positives on normal arcade names.

// Unambiguous severe slurs & profanity blocked even as substrings.
const SUBSTRING_BLOCKLIST = [
  "nigger",
  "nigga",
  "faggot",
  "chink",
  "spic",
  "kike",
  "wetback",
  "tranny",
  "retard",
  "fuck",
  "shit",
  "bitch",
  "cunt",
  "whore",
  "asshole",
  "bastard",
  "motherf",
  "dickhead",
  "cocksuck",
  "blowjob",
  "handjob",
  "jackoff",
  "jerkoff",
  "wanker",
  "dipshit",
  "bullshit",
  "dumbass",
  "jackass",
  "smartass",
  "shitty",
  "fucked",
  "fucker",
  "fuckin",
  "bitches",
  "pussy",
  "dildo",
  "penis",
  "vagina",
  "hitler",
  "swastika",
  "holocaust",
  "pedophil",
  "rapist",
  "kys",
];

// Shorter/ambiguous terms blocked when they match an exact tag or whitespace/separator token.
const TOKEN_BLOCKLIST = new Set([
  "ass",
  "cum",
  "fag",
  "tit",
  "tits",
  "sex",
  "porn",
  "rape",
  "nazi",
  "kkk",
  "cock",
  "dick",
  "piss",
  "slut",
  "twat",
  "crap",
  "anal",
  "anus",
  "boob",
  "boobs",
  "clit",
  "jizz",
  "dyke",
  "coon",
  "gook",
  "beaner",
  "tard",
  "meth",
  "heroin",
  "cocaine",
]);

// Reserved gamer tags that could impersonate staff/system.
const RESERVED_TAGS = new Set([
  "admin",
  "administrator",
  "mod",
  "moderator",
  "system",
  "server",
  "staff",
  "support",
  "official",
  "scanline",
]);

const LEET_I = { "0": "o", "1": "i", "3": "e", "4": "a", "5": "s", "7": "t", "8": "b", "@": "a", "$": "s", "!": "i" };
const LEET_L = { ...LEET_I, "1": "l" };

function decodeLeet(str, map) {
  let out = "";
  for (let i = 0; i < str.length; i++) {
    const ch = str[i];
    out += map[ch] ?? ch;
  }
  return out;
}

function collapseRepeats(str) {
  // Collapse runs of 2+ identical characters to single char for evasion detection (e.g. fuuuuck -> fuck, nigg -> nig).
  // Keep a 2-char variant too so words with natural double letters (nigger, faggot, pussy, asshole) still match!
  const max2 = str.replace(/(.)\1{2,}/g, "$1$1");
  const max1 = str.replace(/(.)\1+/g, "$1");
  return [max2, max1];
}

function buildVariants(raw) {
  const lower = raw.toLowerCase();
  const stripped = lower.replace(/[^a-z0-9@$!]/g, "");
  const variants = new Set();
  for (const map of [LEET_I, LEET_L]) {
    const dec = decodeLeet(stripped, map);
    variants.add(dec);
    for (const c of collapseRepeats(dec)) {
      variants.add(c);
    }
  }
  return [...variants];
}

function extractTokens(raw) {
  const parts = raw.toLowerCase().split(/[\s_\-./:,;|]+/).filter(Boolean);
  const tokens = new Set();
  for (const part of parts) {
    const clean = part.replace(/[^a-z0-9@$!]/g, "");
    if (!clean) continue;
    for (const map of [LEET_I, LEET_L]) {
      const dec = decodeLeet(clean, map);
      tokens.add(dec);
      for (const c of collapseRepeats(dec)) {
        tokens.add(c);
      }
    }
  }
  return tokens;
}

export function checkProfanity(text, { checkReserved = false } = {}) {
  if (typeof text !== "string") {
    return { ok: false, reason: "invalid_text" };
  }
  const trimmed = text.trim();
  if (!trimmed) {
    return { ok: false, reason: "empty" };
  }

  const variants = buildVariants(trimmed);
  if (checkReserved) {
    const plain = trimmed.toLowerCase();
    if (RESERVED_TAGS.has(plain)) {
      return { ok: false, reason: "reserved_tag" };
    }
    for (const v of variants) {
      if (RESERVED_TAGS.has(v)) {
        return { ok: false, reason: "reserved_tag" };
      }
    }
  }

  for (const v of variants) {
    if (TOKEN_BLOCKLIST.has(v)) {
      return { ok: false, reason: "profanity" };
    }
    for (const bad of SUBSTRING_BLOCKLIST) {
      if (v.includes(bad)) {
        return { ok: false, reason: "profanity" };
      }
    }
  }

  const tokens = extractTokens(trimmed);
  for (const tok of tokens) {
    if (TOKEN_BLOCKLIST.has(tok)) {
      return { ok: false, reason: "profanity" };
    }
  }

  return { ok: true };
}

export function validateGamerTag(rawTag) {
  if (typeof rawTag !== "string") {
    return { ok: false, error: "invalid_tag", message: "Tag must be a string" };
  }
  const tag = rawTag.trim().toUpperCase();
  if (tag.length < 3 || tag.length > 12) {
    return { ok: false, error: "invalid_tag", message: "Tag must be 3-12 characters" };
  }
  if (!/^[A-Z0-9_-]{3,12}$/.test(tag)) {
    return {
      ok: false,
      error: "invalid_tag",
      message: "Tag must use only A-Z, 0-9, underscore (_) or hyphen (-)",
    };
  }
  if (/^[_-]+$/.test(tag)) {
    return { ok: false, error: "invalid_tag", message: "Tag must contain at least one letter or digit" };
  }
  const prof = checkProfanity(tag, { checkReserved: true });
  if (!prof.ok) {
    return {
      ok: false,
      error: prof.reason === "reserved_tag" ? "reserved_tag" : "profanity_rejected",
      message: prof.reason === "reserved_tag" ? "Tag is reserved" : "Tag contains disallowed language",
    };
  }
  return { ok: true, tag };
}

export function validateRoomTitle(rawTitle) {
  if (typeof rawTitle !== "string") {
    return { ok: false, error: "invalid_title", message: "Title must be a string" };
  }
  const title = rawTitle.trim().replace(/\s+/g, " ");
  if (title.length < 1 || title.length > 48) {
    return { ok: false, error: "invalid_title", message: "Title must be 1-48 printable ASCII characters" };
  }
  if (!/^[\x20-\x7E]{1,48}$/.test(title)) {
    return { ok: false, error: "invalid_title", message: "Title must be printable ASCII only" };
  }
  const prof = checkProfanity(title, { checkReserved: false });
  if (!prof.ok) {
    return { ok: false, error: "profanity_rejected", message: "Title contains disallowed language" };
  }
  return { ok: true, title };
}
