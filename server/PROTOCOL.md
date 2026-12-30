# Scanline Online — Server API & UDP Relay Protocol (`v1`)

Concise integration contract for **Scanline 240p Wii Menu (BearSSL TLS 1.2)** and wired-in emulator netplay (**FCEUGX** for NES/FDS, **SNES9XGX** for SNES, **Genesis Plus GX (`genplus-gx`)** for Sega Genesis / Mega Drive, and the **5 wired-in RetroArch Arcade/TATE engines** across all 9 Horizontal + TATE slots — libogc non-blocking UDP).

- **Wired-in emulators only:** Active systems are:
  - `system: "nes"` / `engine: "fceugx"`
  - `system: "fds"` / `engine: "fceugx"`
  - `system: "snes"` / `engine: "snes9xgx"`
  - `system: "genesis"` / `engine: "genplus-gx"`
  - `system: "arcade"` (`orientation: "horizontal"`) / `engine`: `"fbalpha2012_cps1"` | `"fbalpha2012_cps2"` | `"fbalpha2012_neogeo"` | `"fbalpha2012"` | `"mame2003_plus"` (5 Horizontal slots)
  - `system: "tate"` (`orientation: "tate"`) / `engine`: `"fbalpha2012_cps1"` | `"fbalpha2012_cps2"` | `"fbalpha2012"` | `"mame2003_plus"` (4 TATE slots; Neo Geo is Horizontal-only)
  No other emulator is supported or referenced.
- **Zero ROMs / Zero BIOS / Zero bundled patches:** Only 64-char hex ROM SHA-256 hashes, compact metadata, ephemeral user-supplied `.ips`/`.bps` patches (`<= 256 KB`, RAM-only during active room handshake), and tiny controller UDP datagrams ever touch the server. HTTP JSON request bodies are hard-capped at `4096` bytes (`413 payload_too_large`).
- **BearSSL Wii friendly:** All HTTP responses return minified JSON with an explicit `Content-Length` header and never use `Transfer-Encoding: chunked`.

### Canonical ROM SHA-256 Conventions (Menu <-> Emulator Match)
- **NES / FDS (`fceugx`):** Raw `.nes`/`.unf`/`.unif`/`.fds` bytes (or first matching ROM entry extracted from `.zip`).
- **SNES (`snes9xgx`):** Extract first `.sfc`/`.smc`/`.fig`/`.swc` entry if `.zip`; if an optional 512-byte SMC/SWC/FIG copier header is present (`raw_len >= 0x2200 && (raw_len % 0x2000) == 512`, matching `SNES9XGX` `CMemory::HeaderRemove()`), **strip the leading 512 bytes** before hashing and before applying `.ips`/`.bps` soft-patches. This guarantees headerless `.sfc`, copier-headered `.smc`, and `.zip` dumps of the same ROM always yield the exact same SHA-256 on both Scanline and `SNES9XGX`.
- **Genesis / Mega Drive (`genplus-gx`):** Extract first `.md`/`.gen`/`.bin`/`.smd` entry if `.zip`; matching `Genesis-Plus-GX` `core/loadrom.c`:
  1. If a 512-byte SMD copier header is present (`raw_len >= 0x4200 && memcmp(buf + 0x100, "SEGA", 4) != 0 && ((raw_len / 512) & 1) && (raw_len % 512) == 0`), **strip the leading 512 bytes and deinterleave each 16 KB (`0x4000`) block** (`dst[i*2] = blk[0x2000+i]`, `dst[i*2+1] = blk[i]`).
  2. If a 16-bit byte-swapped dump is detected (`"ESAGM GE ARDVI E"` or `"ESAGG NESESI"` at `0x100` or `0x80100`), swap each 16-bit word back to canonical big-endian Motorola 68000 order.
  This guarantees `.md`, `.gen`, `.bin`, interleaved `.smd`, and `.zip` dumps of the same Genesis ROM always yield the exact same canonical SHA-256 and soft-patch cleanly on both Scanline and `Genesis Plus GX`.
- **Arcade & TATE (`fbalpha2012_cps1`, `fbalpha2012_cps2`, `fbalpha2012_neogeo`, `fbalpha2012`, `mame2003_plus`):** Canonical SHA-256 of the complete game `.zip` archive as stored under `sd:/roms/arcade/{cps1,cps2,neogeo,classic,mame}/` (Horizontal) or `sd:/roms/arcade/TATE/{cps1,cps2,classic,mame}/` (TATE). BIOS-only ZIPs (`neogeo.zip`, `qsound.zip`, `qsound_hle.zip`, `namco51.zip`, `namco54.zip`) are skipped when indexing playable games; optional BIOS verification metadata (`bios_name`, `bios_sha256`) and `orientation` (`"horizontal"` | `"tate"`) may be attached to the room without ever transferring ROM or BIOS bytes.

---

## 1. HTTP/HTTPS Control Plane

Base path: `/v1`  
Authenticated requests pass: `Authorization: Bearer <64-hex-access_token>`

Error shape (all non-2xx responses):
```json
{"error":"<machine_code>","message":"<short ascii reason>"}
```

### 1.1 Health
- `GET /v1/health` (unauthenticated)  
  `200`: `{"ok":true,"service":"scanline-online","version":"0.1.0","relay_host":"<ipv4>","relay_udp_port":4242,"active_rooms":0,"active_sessions":0}`

### 1.2 Device Identity Auth (Ed25519 — Zero Email/Password)
Wii generates a persistent 32-byte Ed25519 keypair stored on SD (`sd:/menu240/device.key`). Public key is transmitted as 64 lowercase hex chars (raw 32 bytes, no PEM/ASN.1 wrapper).

1. `POST /v1/auth/challenge`  
   Req: `{"pubkey":"<64-hex>"}`  
   `200`: `{"challenge":"<64-hex>","prefix":"SCANLINE-AUTH-V1:","expires_in":60}`
2. `POST /v1/auth/verify`  
   Sign UTF-8 string `"SCANLINE-AUTH-V1:" + challenge` with Ed25519 private key -> 64-byte raw signature (`128-hex`). Challenges are single-use.  
   Req: `{"pubkey":"<64-hex>","challenge":"<64-hex>","signature":"<128-hex>"}`  
   `200`: `{"access_token":"<64-hex>","expires_in":86400,"created":true,"profile":{...}}`
3. `POST /v1/auth/logout` (auth) -> `200`: `{"ok":true}`

### 1.3 Player Profile & Presence
Profile object:
```json
{"player_id":"<16-hex>","handle":"JOEL#4821","tag":"JOEL","discriminator":"4821","color":"gold","icon":"crt","region":"US-E","profile_set":true}
```
- `GET /v1/profile` (auth) -> `200`: `{"profile":{...}}`
- `PUT /v1/profile` (auth)  
  Req (any subset): `{"tag":"JOEL","color":"gold","icon":"crt","region":"US-E"}`  
  Constraints:
  - `tag`: 3–12 ASCII chars `[A-Z0-9_-]`, auto-uppercased, profanity/slur & reserved-name filtered; server auto-assigns unique 4-digit `#NNNN` discriminator.
  - `color`: `gold|green|blue|red|purple|cyan|orange|pink`
  - `icon`: `crt|pad|cart|star|bolt|crown`
  - `region`: `US-E|US-W|EU|JP|OTHER`
- `POST /v1/presence/heartbeat` (auth) -> `200`: `{"ok":true,"server_time":1735530000000}`

### 1.4 Friends & Block List
- `GET /v1/friends` (auth) -> `200`: `{"friends":[{"player_id":"...","handle":"CRT_KID#1092","tag":"CRT_KID","discriminator":"1092","color":"cyan","icon":"pad","region":"US-E","status":"online|in_lobby|in_game|offline","room_id":null,"room_code":null,"title":null}]}`
- `POST /v1/friends` (auth) -> Req: `{"handle":"CRT_KID#1092"}` or `{"player_id":"<16-hex>"}` -> `201`: `{"friend":{...}}`
- `DELETE /v1/friends/:playerId` (auth) -> `200`: `{"ok":true,"removed":true}`
- `GET /v1/blocks` (auth) -> `200`: `{"blocks":[...]}`
- `POST /v1/blocks` (auth) -> Req: `{"handle":"..."}` or `{"player_id":"..."}` -> `201`: `{"blocked":{...}}`  
  (Automatically severs friendship, hides rooms bidirectionally, blocks joining, and kicks blocked guest if currently in host's room.)
- `DELETE /v1/blocks/:playerId` (auth) -> `200`: `{"ok":true,"removed":true}`

### 1.5 Lobby & Rooms
- `POST /v1/rooms` (auth)  
  Req (`system`: `"nes"|"fds"|"snes"|"genesis"|"arcade"|"tate"`, `engine`: wired-in engine for that system, optional `orientation`: `"horizontal"|"tate"` and optional `bios_name`/`bios_sha256`):
  ```json
  {"visibility":"public","system":"arcade","engine":"fbalpha2012_cps2","orientation":"horizontal","title":"Marvel vs. Capcom","rom_sha256":"<64-hex>","region":"US-E","video_timing":"ntsc","mode":"lockstep","delay":2}
  ```
  Optional `[MOD]` fields: `"is_modded":true,"base_rom_sha256":"<64-hex>","patch":{"name":"MyMod.bps","format":"bps","size":4096,"sha256":"<64-hex>"}`.  
  `201`: `{"room":{...}}` — generates unique 4-char code (`23456789ABCDEFGHJKLMNPQRSTUVWXYZ`, no `0/O/1/I`, e.g. `K7M2`), `input_bytes` (`1` for NES/FDS, `2` for SNES, Genesis, Arcade, and TATE), `orientation` (`"horizontal"` | `"tate"`), and shared 32-bit `seed` (`8-hex` for deterministic RAM init).
- `GET /v1/rooms` (auth)  
  Query filters: `?system=all|nes|snes|genesis|arcade|tate&engine=fceugx|snes9xgx|genplus-gx|fbalpha2012_cps1|fbalpha2012_cps2|fbalpha2012_neogeo|fbalpha2012|mame2003_plus&orientation=horizontal|tate&filter=all|classic|modded&rom_sha256=<64-hex>&base_rom_sha256=<64-hex>&region=US-E&limit=20`  
  Returns public non-closed rooms excluding rooms involving mutually blocked players.
- `GET /v1/rooms/:idOrCode` (auth)  
  Polls waiting room state (`waiting` | `launching` | `in_game`). When `launching` or `in_game`, includes caller's private `launch` block:
  ```json
  {
    "launch": {
      "session_id": 305419896,
      "udp_token": "<32-hex (128-bit)>",
      "slot": 0,
      "seat": "P1",
      "role": "host",
      "seed": "<8-hex>",
      "rom_sha256": "<64-hex>",
      "base_rom_sha256": "<64-hex>",
      "is_modded": false,
      "patch": null,
      "system": "arcade",
      "engine": "fbalpha2012_cps2",
      "orientation": "horizontal",
      "input_bytes": 2,
      "video_timing": "ntsc",
      "delay": 2,
      "mode": "lockstep",
      "relay_host": "203.0.113.10",
      "relay_udp_port": 4242,
      "expires_in": 88
    }
  }
  ```
  Scanline maps `launch` directly onto the exact wired-in emulator `.dol`:
  - `sd:/apps/fceugx/boot.dol` (NES/FDS)
  - `sd:/apps/snes9xgx/boot.dol` (SNES)
  - `sd:/apps/genplus-gx/boot.dol` (Genesis — `argv[1]` includes trailing `/`)
  - Horizontal Arcade (`sd:/apps/retroarch-arcade/`): `fbalpha2012_cps1_libretro_wii.dol`, `fbalpha2012_cps2_libretro_wii.dol`, `fbalpha2012_neogeo_libretro_wii.dol`, `fbalpha2012_libretro_wii.dol`, `mame2003_plus_libretro_wii.dol`
  - TATE Vertical Arcade (`sd:/apps/retroarch-arcade-tate/`): `fbalpha2012_cps1_libretro_wii.dol`, `fbalpha2012_cps2_libretro_wii.dol`, `fbalpha2012_libretro_wii.dol`, `mame2003_plus_libretro_wii.dol`
  using the `argv[3..N]` handoff contract (`--netplay=1 --role=host --slot=0 --relay=IP:PORT --room=CODE --session=ID --token=UDP_TOKEN --seed=SEED --romsha=SHA256 --region=ntsc --delay=2 --mode=lockstep`, plus `--engine=... --orientation=horizontal|tate` for Arcade/TATE, and `--patch=... --patchsha=... --basesha=... [--patchtemp=1]` when modded) and mirrors all fields (including `orientation = horizontal|tate`) to `sd:/menu240/netplay.cfg`.
- `POST /v1/rooms/join` (auth) — also `POST /v1/rooms/:idOrCode/join`  
  Req: `{"code":"K7M2","rom_sha256":"<64-hex>"}` (or `{"room_id":"...","base_rom_sha256":"<64-hex>"}` for modded rooms)  
  On hash mismatch -> `409`: `{"error":"rom_mismatch","message":"...","expected_rom_sha256":"<64-hex>","expected_base_rom_sha256":"<64-hex>","is_modded":false,"patch":null,"title":"Super Mario World","system":"snes","engine":"snes9xgx"}`
- `PUT /v1/rooms/:idOrCode/patch` (auth, host only, `Content-Type: application/octet-stream`, `<= 256 KB`)  
  Stages a validated `.ips` (`PATCH..EOF`) or `.bps` (`BPS1+CRC32`) patch strictly in RAM for ephemeral active-room relay (never written to disk).
- `GET /v1/rooms/:idOrCode/patch` (auth, verified room member with matching `base_rom_sha256`)  
  Streams the staged ephemeral patch bytes (`Content-Length` set, no chunked encoding).
- `POST /v1/rooms/:idOrCode/patch/confirm` (auth, guest)  
  Req: `{"rom_sha256":"<64-hex patched ROM SHA-256>"}` -> verifies patched SHA-256, marks guest `patch_synced=true`, and immediately zeroes/purges the ephemeral patch buffer from server RAM.
- `POST /v1/rooms/:idOrCode/ready` (auth)  
  Req: `{"ready":true}` (omit `ready` to toggle). When both P1 & P2 are Ready, transitions room to `launching` and allocates the UDP relay session immediately.
- `POST /v1/rooms/:idOrCode/kick` (auth, host only)  
  Req: `{"player_id":"<16-hex>"}` or `{"slot":1}` -> removes guest, adds guest to room kicklist, resets room to `waiting`.
- `POST /v1/rooms/:idOrCode/leave` (auth)  
  Guest leaving resets room to `waiting`; host leaving closes room and tears down UDP session.

### 1.6 Admin Banlist (`X-Admin-Key: <ADMIN_KEY>`)
- `GET /v1/admin/bans`
- `POST /v1/admin/ban` -> `{"pubkey":"<64-hex>"}` or `{"ip":"1.2.3.4"}` (+ optional `reason`, `expires_in` seconds)
- `DELETE /v1/admin/ban` -> `{"pubkey":"..."}` or `{"ip":"..."}`
- `GET /v1/admin/stats`

---

## 2. Low-Latency UDP Packet Relay (`sl_net_pkt_t`)

Default port: UDP `4242` (IPv4). Zero router port forwarding required: both Wiis send outbound `HELLO` packets, and the relay learns both NAT `ip:port` endpoints automatically.

### 2.1 Binary Wire Struct (Big-Endian / Native Wii PowerPC Order)

```c
#define SL_UDP_MAGIC_0    0x53 /* 'S' */
#define SL_UDP_MAGIC_1    0x4C /* 'L' */
#define SL_UDP_VERSION    1

#define SL_PKT_HELLO          0x01
#define SL_PKT_PING           0x02
#define SL_PKT_PONG           0x03
#define SL_PKT_INPUT          0x04
#define SL_PKT_ROLLBACK_SYNC  0x05
#define SL_PKT_PAUSE          0x06
#define SL_PKT_BYE            0x07

#define SL_SLOT_P1            0x00
#define SL_SLOT_P2            0x01
#define SL_SLOT_SERVER        0xFF

#define SL_CMD_PAUSE          0x01 /* PAUSE/INPUT: paused; PING/PONG: 0=relay echo, 1=peer ping */
#define SL_CMD_PING_PEER      0x01
#define SL_CMD_RESET          0x02
#define SL_CMD_FDS_FLIP       0x04
#define SL_CMD_LEAVE          0x08
#define SL_CMD_INPUT_16BIT    0x10 /* INPUT: 2-byte BE u16 per frame (SNES, Genesis, Arcade/TATE; 38-byte packet) */

typedef struct __attribute__((packed)) {
    uint8_t  magic[2];      /* offset 0..1:  'S', 'L' */
    uint8_t  ver_type;      /* offset 2:     (1 << 4) | (type & 0x0F) */
    uint8_t  slot;          /* offset 3:     0=P1, 1=P2, 0xFF=server */
    uint32_t session_id;    /* offset 4..7:  big-endian u32 from launch.session_id */
    uint32_t auth_tag;      /* offset 8..11: truncated HMAC-SHA256(udp_token, pkt_zero_tag)[0..3] */
    uint32_t frame;         /* offset 12..15: big-endian u32 frame number */
    uint32_t ack_frame;     /* offset 16..19: highest contiguous remote frame received */
    uint8_t  count;         /* offset 20:    valid input frames (0..8) or sync chunk idx */
    uint8_t  cmd;           /* offset 21:    SL_CMD_* bitflags (0x10 = 16-bit SNES/Genesis input) */
    uint8_t  payload[8];    /* offset 22..29: NES inputs[0..7] / 8B ping ts / sync hash */
} sl_net_pkt_t;             /* 30 bytes fixed NES packet (max 1222B for ROLLBACK_SYNC) */

typedef struct __attribute__((packed)) {
    uint8_t  magic[2];      /* offset 0..1:  'S', 'L' */
    uint8_t  ver_type;      /* offset 2:     (1 << 4) | SL_PKT_INPUT */
    uint8_t  slot;          /* offset 3:     0=P1, 1=P2 */
    uint32_t session_id;    /* offset 4..7:  big-endian u32 from launch.session_id */
    uint32_t auth_tag;      /* offset 8..11: truncated HMAC-SHA256(udp_token, full_38B_zero_tag)[0..3] */
    uint32_t frame;         /* offset 12..15: big-endian u32 starting frame number */
    uint32_t ack_frame;     /* offset 16..19: highest contiguous remote frame received */
    uint8_t  count;         /* offset 20:    valid 16-bit frames packed (1..8) */
    uint8_t  cmd;           /* offset 21:    SL_CMD_INPUT_16BIT (0x10) | SL_CMD_* flags */
    uint16_t inputs[8];     /* offset 22..37: big-endian u16 sliding window (inputs[0]=frame, [1]=frame-1...) */
} sl_net_16bit_pkt_t;       /* 38 bytes fixed SNES/Genesis input packet (66B w/ IP+UDP -> 31.7 kbps @ 60 fps) */
```

#### SNES 16-Bit Controller Bitmask (`inputs[i]`, Big-Endian `uint16_t`)
Matches `SNES9XGX` (`source/snes9x/snes9x.h` `SNES_*_MASK`, standard SNES serial shift order):
- Bit 15 (`0x8000`): `B` · Bit 14 (`0x4000`): `Y` · Bit 13 (`0x2000`): `SELECT` · Bit 12 (`0x1000`): `START`
- Bit 11 (`0x0800`): `UP` · Bit 10 (`0x0400`): `DOWN` · Bit 9 (`0x0200`): `LEFT` · Bit 8 (`0x0100`): `RIGHT`
- Bit 7 (`0x0080`): `A` · Bit 6 (`0x0040`): `X` · Bit 5 (`0x0020`): `L (TL)` · Bit 4 (`0x0010`): `R (TR)`
- Bits 3..0 (`0x000F`): Reserved (`0`).

#### Genesis 6-Button Controller Bitmask (`inputs[i]`, Big-Endian `uint16_t`)
Matches `Genesis Plus GX` (`core/input_hw/input.h` `INPUT_*`, native `input.pad[slot]`):
- Bit 0 (`0x0001`): `UP` (`INPUT_UP`)
- Bit 1 (`0x0002`): `DOWN` (`INPUT_DOWN`)
- Bit 2 (`0x0004`): `LEFT` (`INPUT_LEFT`)
- Bit 3 (`0x0008`): `RIGHT` (`INPUT_RIGHT`)
- Bit 4 (`0x0010`): `B` (`INPUT_B`)
- Bit 5 (`0x0020`): `C` (`INPUT_C`)
- Bit 6 (`0x0040`): `A` (`INPUT_A`)
- Bit 7 (`0x0080`): `START` (`INPUT_START`)
- Bit 8 (`0x0100`): `Z` (`INPUT_Z`)
- Bit 9 (`0x0200`): `Y` (`INPUT_Y`)
- Bit 10 (`0x0400`): `X` (`INPUT_X`)
- Bit 11 (`0x0800`): `MODE` (`INPUT_MODE`)
- Bits 15..12 (`0xF000`): Reserved (`0`).

#### Arcade & TATE 12-Bit Controller Bitmask (`inputs[i]`, Big-Endian `uint16_t`)
Shared across all 5 wired-in RetroArch Arcade/TATE engines (`fbalpha2012_cps1`, `fbalpha2012_cps2`, `fbalpha2012_neogeo`, `fbalpha2012`, `mame2003_plus`), covering 6-button CPS1/CPS2 fighters, 4-button Neo Geo, classic arcade, and vertical TATE shmups:
- Bit 0 (`0x0001`): `UP`
- Bit 1 (`0x0002`): `DOWN`
- Bit 2 (`0x0004`): `LEFT`
- Bit 3 (`0x0008`): `RIGHT`
- Bit 4 (`0x0010`): `B1` (LP / Shot / Neo Geo A)
- Bit 5 (`0x0020`): `B2` (MP / Bomb / Neo Geo B)
- Bit 6 (`0x0040`): `B3` (HP / Neo Geo C)
- Bit 7 (`0x0080`): `B4` (LK / Neo Geo D)
- Bit 8 (`0x0100`): `B5` (MK)
- Bit 9 (`0x0200`): `B6` (HK)
- Bit 10 (`0x0400`): `COIN` (Coin / Select)
- Bit 11 (`0x0800`): `START` (1P / 2P Start)
- Bits 15..12 (`0xF000`): Reserved (`0`).

**Backwards compatibility:** Existing 30-byte NES `sl_net_pkt_t` packets leave `SL_CMD_INPUT_16BIT` (`0x10`) cleared (`0`) and carry 8×1-byte NES joypad masks in `payload[0..7]`. SNES (`snes9xgx`), Genesis (`genplus-gx`), and Arcade/TATE (`fbalpha2012_cps1`, `fbalpha2012_cps2`, `fbalpha2012_neogeo`, `fbalpha2012`, `mame2003_plus`) sessions set `SL_CMD_INPUT_16BIT` (`0x10`) and carry 8×2-byte big-endian `uint16_t` masks in `payload[0..15]` (`38` bytes total). The HMAC-SHA256 `auth_tag` covers the entire packet (`30` or `38` bytes), and the relay validates `count <= 8 && count * input_bytes <= payload.length` before re-stamping and forwarding.

### 2.2 Authentication (`auth_tag`)
1. Zero bytes `8..11` (`auth_tag`) in the packet buffer.
2. Compute `HMAC-SHA256(key = 16-byte raw udp_token, msg = full packet bytes)`.
3. Copy the first 4 bytes of the digest into `auth_tag` (bytes `8..11`).
4. On relay forwarding from P1 -> P2 (or P2 -> P1), the relay verifies the sender's `auth_tag` with the sender's `udp_token` and re-stamps `auth_tag` with the recipient's `udp_token` before sending. Spoofed packets are silently dropped.

### 2.3 Packet Semantics & Lifecycle
| Type | Direction | Behavior |
|---|---|---|
| `HELLO` (`0x01`) | Wii -> Relay -> Wii | Learns sender NAT `ip:port`. Relay replies (`slot=0xFF`) with `cmd` bitmask (`0x01`=P1 online, `0x02`=P2 online, `0x03`=both paired). When `0x03` is reached, relay immediately notifies both peers and transitions room to `in_game`. |
| `PING` (`0x02`) | Wii -> Relay (or Peer) | `cmd & 0x01 == 0`: Relay immediately echoes `PONG` (`slot=0xFF`) with identical `frame` + 8-byte `payload` for relay RTT. `cmd & 0x01 == 1`: Forwarded to other peer for end-to-end RTT. |
| `PONG` (`0x03`) | Relay/Peer -> Wii | Echoed RTT timestamp reply. |
| `INPUT` (`0x04`) | Wii -> Relay -> Peer | 30-byte redundant NES window (8×1B, `SL_CMD_INPUT_16BIT=0`) or 38-byte redundant SNES/Genesis window (8×2B BE `u16`, `SL_CMD_INPUT_16BIT=1`). Forwarded immediately. |
| `ROLLBACK_SYNC` (`0x05`) | Wii -> Relay -> Peer | 30-byte 60-frame CRC32 desync check (`payload[0..3]`) or up to 1200-byte compressed `FCSX` resync chunk. Forwarded immediately. |
| `PAUSE` (`0x06`) | Wii -> Relay -> Peer | Synchronized pause/resume notification from Scanline pause overlay (`sl_pause_ex`). |
| `BYE` (`0x07`) | Wii -> Relay -> Peer | Clean exit (`EXIT TO SCANLINE?`). Forwarded to opponent; server immediately tears down the UDP session and closes the room. |

### 2.4 Timeouts & Rate Limits
- Waiting room idle TTL: `120s` (refreshed on member poll/action).
- Launch handshake TTL (`launching` -> both `HELLO`): `90s`.
- Active UDP session idle timeout: `30s` without valid packets -> automatic session & room cleanup.
- Per-peer UDP limit: `240 pkt/s` (burst `80`), well above 60 Hz gameplay while blocking floods.
