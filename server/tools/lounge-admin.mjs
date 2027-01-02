#!/usr/bin/env node
// Owner CLI helper for Scanline Lounge v1 admin actions.
// NEVER stores or commits secrets — reads token from SCANLINE_ADMIN_TOKEN / ADMIN_KEY,
// --token-file, or live over SSH (--ssh-droplet) directly into memory.

import { execFileSync } from "node:child_process";
import fs from "node:fs";

const DEFAULT_URL = process.env.SCANLINE_URL || "https://ff3mmo.com/scanline";

function usage() {
  console.error(`Usage:
  node lounge-admin.mjs [--url <base>] [--token-file <path> | --ssh-droplet] <command> [args...]

Commands:
  status
  announce [--replace] [--no-broadcast] <text...>
  clear-news
  kick [--cooldown <sec>] [--silent] <target> [reason...]
  ban [--kind nick|client_id|ip|pubkey] [--mute] [--expires <sec>] <target> [reason...]
  unban [--kind nick|client_id|ip|pubkey] <target>
  clear [lobby|room:<id>|all]

Auth (first available):
  1. SCANLINE_ADMIN_TOKEN or ADMIN_KEY environment variable
  2. --token-file <path> (raw token or KEY=VALUE env file containing ADMIN_KEY=)
  3. --ssh-droplet (reads ADMIN_KEY in memory from root@droplet:/etc/scanline-online.env)`);
  process.exit(2);
}

function parseTokenFile(filePath) {
  const raw = fs.readFileSync(filePath, "utf8");
  for (const line of raw.split(/\r?\n/)) {
    const trimmed = line.trim();
    if (!trimmed || trimmed.startsWith("#")) continue;
    if (trimmed.startsWith("LOUNGE_ADMIN_TOKEN=")) return trimmed.slice("LOUNGE_ADMIN_TOKEN=".length).trim();
    if (trimmed.startsWith("ADMIN_KEY=")) return trimmed.slice("ADMIN_KEY=".length).trim();
  }
  return raw.trim();
}

function readTokenFromDroplet() {
  const out = execFileSync(
    "ssh",
    [
      "-o",
      "ConnectTimeout=10",
      "-o",
      "BatchMode=yes",
      "droplet",
      "awk -F= '/^(LOUNGE_ADMIN_TOKEN|ADMIN_KEY)=/{v=$2} END{print v}' /etc/scanline-online.env",
    ],
    { encoding: "utf8", stdio: ["ignore", "pipe", "inherit"] }
  );
  return out.trim();
}

const args = process.argv.slice(2);
let baseUrl = DEFAULT_URL;
let tokenFile = null;
let useDroplet = false;

while (args.length > 0 && args[0].startsWith("--")) {
  const flag = args.shift();
  if (flag === "--url") {
    baseUrl = args.shift();
  } else if (flag === "--token-file") {
    tokenFile = args.shift();
  } else if (flag === "--ssh-droplet") {
    useDroplet = true;
  } else if (flag === "--help" || flag === "-h") {
    usage();
  } else {
    console.error(`Unknown option: ${flag}`);
    usage();
  }
}

const cmd = args.shift();
if (!cmd) usage();

let token = process.env.SCANLINE_ADMIN_TOKEN || process.env.ADMIN_KEY || "";
if (!token && tokenFile) token = parseTokenFile(tokenFile);
if (!token && useDroplet) token = readTokenFromDroplet();
if (!token) {
  console.error("Error: No admin token found. Set SCANLINE_ADMIN_TOKEN, pass --token-file, or pass --ssh-droplet.");
  process.exit(1);
}

baseUrl = baseUrl.replace(/\/+$/, "");

async function main() {
  if (cmd === "status") {
    const res = await fetch(`${baseUrl}/v1/admin/lounge`, {
      headers: { Authorization: `Bearer ${token}` },
    });
    const data = await res.json();
    console.log(JSON.stringify(data, null, 2));
    process.exit(res.ok ? 0 : 1);
  }

  let body = null;
  if (cmd === "announce") {
    let replace = false;
    let broadcast = true;
    while (args.length > 0 && args[0].startsWith("--")) {
      const f = args.shift();
      if (f === "--replace") replace = true;
      else if (f === "--no-broadcast") broadcast = false;
      else usage();
    }
    const text = args.join(" ").trim();
    if (!text) usage();
    body = { action: "announce", text, replace, broadcast };
  } else if (cmd === "clear-news" || cmd === "clear_announcements") {
    body = { action: "clear_announcements" };
  } else if (cmd === "kick") {
    let cooldownSec;
    let silent = false;
    while (args.length > 0 && args[0].startsWith("--")) {
      const f = args.shift();
      if (f === "--cooldown") cooldownSec = Number(args.shift());
      else if (f === "--silent") silent = true;
      else usage();
    }
    const target = args.shift();
    if (!target) usage();
    const reason = args.join(" ").trim();
    body = { action: "kick", target, reason, silent, ...(cooldownSec ? { cooldown_sec: cooldownSec } : {}) };
  } else if (cmd === "ban") {
    let kind;
    let mode = "ban";
    let expiresIn;
    while (args.length > 0 && args[0].startsWith("--")) {
      const f = args.shift();
      if (f === "--kind") kind = args.shift();
      else if (f === "--mute") mode = "mute";
      else if (f === "--expires") expiresIn = Number(args.shift());
      else usage();
    }
    const target = args.shift();
    if (!target) usage();
    const reason = args.join(" ").trim();
    body = {
      action: "ban",
      target,
      mode,
      reason,
      ...(kind ? { kind } : {}),
      ...(expiresIn ? { expires_in: expiresIn } : {}),
    };
  } else if (cmd === "unban") {
    let kind;
    while (args.length > 0 && args[0].startsWith("--")) {
      const f = args.shift();
      if (f === "--kind") kind = args.shift();
      else usage();
    }
    const target = args.shift();
    if (!target) usage();
    body = { action: "unban", target, ...(kind ? { kind } : {}) };
  } else if (cmd === "clear" || cmd === "clear_chat") {
    const channel = args.shift() || "lobby";
    body = { action: "clear_chat", channel };
  } else {
    console.error(`Unknown command: ${cmd}`);
    usage();
  }

  const res = await fetch(`${baseUrl}/v1/admin/lounge`, {
    method: "POST",
    headers: {
      Authorization: `Bearer ${token}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify(body),
  });
  const data = await res.json();
  console.log(JSON.stringify(data, null, 2));
  process.exit(res.ok ? 0 : 1);
}

main().catch((err) => {
  console.error(err.message || err);
  process.exit(1);
});
