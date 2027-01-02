# Scanline v2.5.0 — Community Launch Pack

> **Note for Joel:** Nothing has been posted externally. Copy-paste and tweak any post below whenever you're ready. Attach real CRT photos (see the `r/crtgaming` photo tips!) or the crisp 240p captures from `docs/screenshots/`.

- **Landing Page:** `https://joeltco.github.io/scanline/`
- **GitHub Repo:** `https://github.com/joeltco/scanline`
- **Latest Release:** `https://github.com/joeltco/scanline/releases/latest`

---

## 1. r/crtgaming

**Suggested Title:**
`I built Scanline — a native 240p deflicker-off CRT launcher for the Nintendo Wii with Online Netplay, 240p Lounge chat & rotated 90° TATE lobbies (v2.5.0)`

**CRT Photo Tips Before Posting (r/crtgaming loves real tube shots!):**
- Photograph your actual CRT running Scanline's 240p Title Screen, horizontal Arcade/SNES Online Lobby, and (if you have a rotated tube) the 90° TATE Online Lobby (`DoDonPachi` / `19XX` / `ESP Ra.De.`).
- Lock your phone camera shutter speed to **1/60s** (matches NTSC 60 Hz so there's no dark rolling scan bar) and ISO around 100–200 in a dim room.
- Include at least one close-up of the scanlines on the pixel font + one shot of the full set.

**Post Body (comment or image-gallery caption):**
```markdown
If you use a Nintendo Wii as a 240p CRT emulation box, you probably know the pain of bouncing through 480i deflicker-blurred menus, mismatched emulator configs, and clunky RetroArch navigation on a 15 kHz tube.

I built **Scanline** (`v2.5.0`) to be a dedicated **native 240p NTSC CRT launcher** for the Wii Homebrew Channel:

- **True 240p NTSC, Deflicker-Off (`DF:OFF`)**: Every menu screen, modal, and emulator profile runs in true 240p progressive NTSC with the Wii deflicker filter disabled, strict **16px overscan safe area** so nothing gets cut off on consumer CRTs, and exact **1:1 224-in-240** vertical centering for arcade games.
- **Scanline Lounge (240p Lobby Chat & Roster)**: Built-in 3-tab CRT social hub (`ROOMS` | `CHAT` | `ONLINE`) with live `#lobby` / `#room` IRC chat, server `[NEWS]` announcements, live player roster with direct room-join/invite jumps, plug-and-play IOS58 USB keyboard support, Quick-Chat wheel, and a compact 240p on-screen keyboard — all inside the 16px CRT safe border in both Horizontal and 90° TATE modes.
- **Rotated 90° TATE Mode**: Dedicated native `240×320` portrait UI for vertical CRT setups — including rotated TATE-only online lobbies and waiting rooms for vertical shmups (FBA2012, CPS1/CPS2, MAME2003+).
- **Scanline Online Netplay**: Play **NES, SNES, Genesis, and Arcade (+ TATE)** online directly from real Wii hardware on your CRT. Pick any game in your library and hit **PLAY ONLINE** for locked-game room setup (no re-picking ROMs), share a 4-character room code, and verify matching ROMs by SHA-256.
- **`.ips` / `.bps` Mod Picker in RAM**: Keep clean base ROMs and drop translations or ROM hacks in `sd:/patches/<system>/` — Scanline soft-patches in RAM offline or in modded online lobbies.
- **31/31 Pinned Auto-Installing Engines**: Open **System → Download Missing Engines** right on the Wii to fetch and SHA-256 verify all 31 pinned 240p-configured emulator builds over TLS 1.2 (plus optional WiiWare 240p GCT support for Mega Man 9, Mega Man 10, and FFIV: The After Years).
- **Standalone HBC App (Zero NAND Writes)**: Extract `Scanline-2.5.0-SD.zip` to a FAT32 SD card and launch from Homebrew Channel. No ROMs or BIOS included — bring your own games.

**Website & Screenshots:** https://joeltco.github.io/scanline/
**GitHub & Latest SD ZIP:** https://github.com/joeltco/scanline/releases/latest

Happy to answer any questions about the 240p video pipeline, TATE centering, or Wii netplay!
```

---

## 2. r/WiiHacks

**Suggested Title:**
`[Release] Scanline v2.5.0 — Native 240p CRT Retro Launcher for Homebrew Channel with Scanline Lounge 240p Chat, Online Netplay, Mod Picker & 31 Pinned Engines`

**Post Body:**
```markdown
Hey r/WiiHacks! Sharing **Scanline v2.5.0**, an open-source (GPLv2) standalone Homebrew Channel launcher built specifically for playing retro consoles, arcade sets, PC FPS ports, and 240p WiiWare on a **Nintendo Wii hooked up to a 240p CRT** (or 240p-capable scaler).

### Key Features in v2.5.0
- **Scanline Lounge v1 (240p Lobby Chat & Roster)**: 3-tab CRT social hub (`ROOMS` | `CHAT` | `ONLINE`) with live `#lobby` & `#room` IRC chat, gold `[NEWS]` announcements, live player roster with direct room joins/invites, plug-and-play IOS58 USB HID keyboard support, Quick-Chat wheel, and a compact 240p on-screen keyboard (works in both Horizontal and 90° TATE modes).
- **Standalone HBC App — Zero NAND Writes**: Just extract `Scanline-2.5.0-SD.zip` to your FAT32 SD card root and launch from Homebrew Channel. No cIOS changes, no channel installation, and optional Priiloader autoboot stays 100% manual.
- **31/31 Pinned Auto-Installing Engines on Wii**: Head to **System → Download Missing Engines** to automatically download and SHA-256 verify all **31 pinned engine destinations** (25 unique MEM1-safe DOLs, including 8 netplay builds and clean-room MIT builds for EDuke32, NBlood, VoidSW, MAME 2003-Plus, Stella 2014, blueMSX, and Genesis Plus GX SMS/Game Gear) directly from signed GitHub releases over BearSSL TLS 1.2.
- **Scanline Online Netplay (NES, SNES, Genesis, Arcade + TATE)**: Browse live lobbies or press **PLAY ONLINE** straight from any game for locked-game room creation, 4-character room codes, ping indicators, and SHA-256 ROM matching.
- **Rotated 90° TATE Online Lobby**: Native rotated `240×320` lobby & waiting room for vertical CRT shmups.
- **Offline & Online `.ips` / `.bps` Mod Picker**: Drop patches in `sd:/patches/<system>/` and soft-patch in RAM without duplicating or modifying base ROMs.
- **Universal IOS58 Controller & Keyboard Support**: Works with Wii Remote, Classic Controller, GameCube controller, standard USB gamepads (`Select` / `-` / `Z` switches between Games and System), and plug-and-play USB HID keyboards for Lounge chat.
- **Signed In-App Updates with Rollback**: P-256 cryptographically verified updates over TLS 1.2 with automatic trial rollback if unconfirmed.
- **Unlimited Fast ROM Scanning**: Scans thousands of ROMs cleanly across systems with lazy on-demand SHA-256 indexing.

*(Note: Zero ROMs, BIOS, patches, or copyrighted game data are included — players supply their own games.)*

- **Project Page & Screenshots:** https://joeltco.github.io/scanline/
- **Download (`Scanline-2.5.0-SD.zip`):** https://github.com/joeltco/scanline/releases/latest
- **Source Code (GPLv2):** https://github.com/joeltco/scanline

Feedback, bug reports, and CRT test reports are very welcome!
```

---

## 3. GBAtemp (Wii — Homebrew Release Thread)

**Section:** `Nintendo Wii → Wii - Emulation and Homebrew`
**Thread Title:** `[Release] Scanline v2.5.0 — Native 240p CRT Retro Launcher, Scanline Lounge & Online Netplay for Wii`

**Post Body (BBCode):**
```bbcode
[CENTER][IMG]https://joeltco.github.io/scanline/og-preview.png[/IMG]

[SIZE=6][B]Scanline v2.5.0 for Nintendo Wii[/B][/SIZE]
[B]Native 240p NTSC CRT Retro Launcher, Scanline Lounge & Online Netplay for Homebrew Channel[/B]

[URL='https://github.com/joeltco/scanline/releases/latest'][B]⬇ Download Latest (Scanline-2.5.0-SD.zip)[/B][/URL]  •  [URL='https://joeltco.github.io/scanline/'][B]🌐 Project Website & Gallery[/B][/URL]  •  [URL='https://github.com/joeltco/scanline'][B]💻 GitHub Source (GPLv2)[/B][/URL][/CENTER]

[HR][/HR]

[SIZE=4][B]Overview[/B][/SIZE]
[B]Scanline[/B] is a standalone Homebrew Channel launcher built strictly for true [B]240p NTSC CRT[/B] setups with the Wii deflicker filter disabled ([CODE]DF:OFF[/CODE]). It requires [B]zero NAND writes[/B] and includes zero ROMs or BIOS files — just extract to a FAT32 SD card and launch from HBC.

[SIZE=4][B]Highlights (v2.5.0)[/B][/SIZE]
[LIST]
[*][B]Scanline Lounge v1 (240p Lobby Chat & Roster)[/B] — 3-tab CRT social hub ([CODE]ROOMS[/CODE] | [CODE]CHAT[/CODE] | [CODE]ONLINE[/CODE]) with live [CODE]#lobby[/CODE] & [CODE]#room[/CODE] IRC chat, server [CODE][NEWS][/CODE] announcements, plug-and-play IOS58 USB keyboard support, Quick-Chat wheel, and a compact 240p on-screen keyboard in both Horizontal and 90° TATE modes.
[*][B]True 240p NTSC Deflicker-Off[/B] — Strict 16px CRT overscan safe area, silent title screen, and exact 1:1 224-in-240 vertical centering for arcade games.
[*][B]Scanline Online Netplay[/B] — NES (FCEUGX), SNES (SNES9XGX), Genesis (GenPlusGX), and Arcade + TATE (5 clean-room MIT netplay DOLs). Includes locked-game [B]PLAY ONLINE[/B] room setup straight from any title, 4-char room codes, and SHA-256 ROM matching.
[*][B]Rotated 90° TATE Mode[/B] — Native 240×320 portrait lobby and waiting room for vertical CRT shmups.
[*][B].IPS / .BPS Mod Picker[/B] — Place translations or ROM hacks in [CODE]sd:/patches/<system>/[/CODE] to soft-patch in RAM offline or in modded online lobbies.
[*][B]31/31 Pinned Auto-Installing Engines[/B] — Open [B]System → Download Missing Engines[/B] on your Wii to fetch and SHA-256 verify all 31 pinned engine destinations (25 unique MEM1-safe DOLs) from signed GitHub releases over BearSSL TLS 1.2.
[*][B]Signed Updates with Trial Rollback[/B] — Automatic non-blocking P-256 signed updates over TLS 1.2 with automatic rollback if unconfirmed.
[*][B]Universal IOS58 Controls & USB Keyboard[/B] — Wii Remote, Classic Controller, GameCube controller, USB pads, and plug-and-play USB HID keyboards.
[*][B]WiiWare 240p Support[/B] — Clean-room GPLv2 [CODE]gecko-boot.dol[/CODE] helper bundled for US Mega Man 9 ([CODE]WR9E[/CODE]), Mega Man 10 ([CODE]WRXE[/CODE]), and Final Fantasy IV: The After Years ([CODE]WF4E[/CODE]).
[/LIST]

[SIZE=4][B]Screenshots[/B][/SIZE]
[SPOILER="240p Screenshots (Title, Online Lobby, 90° TATE, Mod Picker)"]
[CENTER][IMG]https://joeltco.github.io/scanline/screenshots/title-screen.png[/IMG]
[IMG]https://joeltco.github.io/scanline/screenshots/online-lobby-horiz.png[/IMG]
[IMG]https://joeltco.github.io/scanline/screenshots/online-lobby-tate.png[/IMG]
[IMG]https://joeltco.github.io/scanline/screenshots/mod-picker.png[/IMG][/CENTER]
[/SPOILER]

[SIZE=4][B]Quick Start[/B][/SIZE]
[LIST=1]
[*]Back up your FAT32 SD card and download [B]Scanline-2.5.0-SD.zip[/B] from the [URL='https://github.com/joeltco/scanline/releases/latest']GitHub Releases[/URL] page.
[*]Extract the ZIP directly to the root of your SD card (confirm [CODE]sd:/apps/menu240/boot.dol[/CODE], [CODE]factory.dol[/CODE], and [CODE]factory.sig[/CODE] exist).
[*]Launch [B]Scanline[/B] from the Homebrew Channel. Press [B]Select[/B] (Wiimote/Classic [CODE]-[/CODE], GameCube [CODE]Z[/CODE], or USB [CODE]Select[/CODE]) to open [B]System → Download Missing Engines[/B], then add your own games using [CODE]FOLDERS.txt[/CODE].
[/LIST]
```

---

## 4. WiiBrew.org Wiki Page (Wikitext)

**Target Page Title:** `Scanline` (`https://wiibrew.org/wiki/Scanline`)

```mediawiki
{{Infobox homebrew
| title       = Scanline
| image       = Scanline_icon.png
| type        = loader
| author      = Scanline contributors (joeltco)
| version     = 2.5.0
| licence     = GPLv2
| download    = https://github.com/joeltco/scanline/releases/latest
| website     = https://joeltco.github.io/scanline/
| source      = https://github.com/joeltco/scanline
| peripherals = {{Wiimote}} {{ClassicController}} {{GCNController}} {{USBKeyboard}} {{FrontSD}} {{WiFi}}
| hbc         = 1
}}

'''Scanline''' is a standalone [[Homebrew Channel]] retro game launcher for the Nintendo Wii designed specifically for native '''NTSC 240p CRT''' displays with the deflicker filter turned off. It runs entirely from a FAT32 SD card with zero NAND writes and supports built-in online netplay, rotated 90° TATE lobbies, RAM-based <code>.ips</code>/<code>.bps</code> patching, and on-console emulator downloading.

== Features ==
* '''True 240p NTSC (Deflicker-Off)''': Runs the launcher UI and configured emulator profiles in progressive 240p with strict 16px CRT overscan bounds and 1:1 224-in-240 vertical centering for arcade games.
* '''Scanline Lounge (240p Lobby Chat & Roster)''': 3-tab CRT social hub (<code>ROOMS</code> | <code>CHAT</code> | <code>ONLINE</code>) with live <code>#lobby</code> and <code>#room</code> IRC chat, server <code>[NEWS]</code> announcements, plug-and-play IOS58 USB HID keyboard input, Quick-Chat wheel, and a compact 240p on-screen keyboard in both Horizontal and 90° TATE modes.
* '''Scanline Online Netplay''': Supports online play for NES, SNES, Sega Genesis, and Arcade (horizontal and TATE) across 8 netplay-enabled Wii emulator DOLs with SHA-256 ROM matching, 4-character room codes, and direct locked-game room creation.
* '''Rotated 90° TATE Mode''': Native 240×320 rotated UI for vertical CRT shmups, including TATE-only online lobbies and waiting rooms.
* '''.IPS / .BPS Mod Picker''': Soft-patches ROM hacks and fan translations in RAM from <code>sd:/patches/&lt;system&gt;/</code> without modifying base ROMs (works both offline and online).
* '''31/31 Pinned Engines''': ''System → Download Missing Engines'' fetches and SHA-256 verifies all 31 pinned engine destinations (25 unique MEM1-safe DOLs) from signed GitHub releases over BearSSL TLS 1.2.
* '''Signed Updates with Trial Rollback''': Verifies P-256 signed updates over TLS 1.2 and rolls back automatically if a trial boot is not confirmed.
* '''WiiWare 240p Helper''': Bundles a clean-room GPLv2 helper (<code>gecko-boot.dol</code>) and verified 240p/deflicker-off GCT lists for US releases of ''Mega Man 9'' (<code>WR9E</code>), ''Mega Man 10'' (<code>WRXE</code>), and ''Final Fantasy IV: The After Years'' (<code>WF4E</code>).
* '''Zero NAND Writes''': Standalone Homebrew Channel application; no games, BIOS, or console modifications are included.

== Controls ==
{| class="wikitable"
! Action !! Wii Remote / Classic !! GameCube !! USB Pad
|-
| Navigate || {{WiimoteDPad}} || {{GCDPad}} / {{GCControlStick}} || D-Pad / Stick
|-
| Open / Confirm || {{WiimoteAButton}} || {{GCAButton}} || A
|-
| Back / Title Screen || {{WiimoteBButton}} || {{GCBButton}} || B
|-
| Switch Games / System || {{WiimoteMinusButton}} || {{GCZButton}} || Select / Back
|-
| Page Left / Right || {{WiimoteDPadLeft}} / {{WiimoteDPadRight}} || {{GCDPadLeft}} / {{GCDPadRight}} || Left / Right
|}

== Installation ==
# Download <code>Scanline-2.5.0-SD.zip</code> from the [https://github.com/joeltco/scanline/releases/latest GitHub Releases page].
# Extract the archive to the root of a FAT32 SD card so that <code>sd:/apps/menu240/boot.dol</code>, <code>factory.dol</code>, and <code>factory.sig</code> are present.
# Launch '''Scanline''' from the [[Homebrew Channel]].
# Open '''System → Download Missing Engines''' (requires Wi-Fi) to download verified emulators, then place your own games and BIOS according to <code>sd:/FOLDERS.txt</code>.

== External Links ==
* [https://joeltco.github.io/scanline/ Official Website & Screenshots]
* [https://github.com/joeltco/scanline GitHub Repository]
* [https://github.com/joeltco/scanline/releases Latest Releases]

[[Category:Homebrew loaders]]
[[Category:Open source homebrew]]
```

---

## 5. Open Shop Channel (`oscwii.org`) Submission Checklist

Open Shop Channel packages Wii Homebrew Channel apps from GitHub repositories via PR to `OpenShopChannel/osc-dl` / the OSC packages repository (`https://github.com/OpenShopChannel/osc-packages` or current OSC submission guide at `https://oscwii.org/submit`).

### Pre-Submission Verification (Scanline v2.5.0)
- [x] **`icon.png` dimensions**: Verified `128×48` PNG (`1.7 KB`) at repo root & `apps/menu240/icon.png` — meets HBC/OSC exact `128×48` requirement.
- [x] **`meta.xml` validity**: Valid UTF-8 XML (`<app version="1">`) with `<name>`, `<coder>`, `<version>2.5.0</version>`, `<short_description>`, `<long_description>`, `<no_ios_reload/>`, and `<ahb_access/>`.
- [ ] **Optional `<release_date>` tag in `meta.xml`** (for a future release): OSC recommends `<release_date>YYYYMMDDHHMMSS</release_date>` (e.g., `20270101204132`) inside `<app>` so OSC sorts release timestamps cleanly.
- [x] **Open-source license & zero copyrighted content**: GPLv2 `LICENSE` present; zero ROMs, BIOS, or copyrighted artwork included.
- [x] **ZIP layout check (`Scanline-2.5.0-SD.zip`)**:
  - Must extract relative to SD root with `apps/menu240/boot.dol`, `apps/menu240/meta.xml`, `apps/menu240/icon.png`, `apps/menu240/factory.dol`, `apps/menu240/factory.sig`, and `apps/menu240/gecko-boot.dol`.
  - Confirm `unzip -l Scanline-2.5.0-SD.zip | head -n 30` has NO top-level wrapper folder (files start at `apps/...`, `menu240/...`, etc.).
- [ ] **OSC `slug` & manifest**:
  - Suggested slug: `scanline` (or `menu240` matching `apps/menu240/`). Note: OSC typically matches the app folder name (`apps/<slug>/`), so confirm whether OSC prefers slug `menu240` or `scanline` during submission!
  - Category: `utilities` (or `emulators` — check OSC category enum).
  - Source type: GitHub Release asset matching `Scanline-*-SD.zip` from `joeltco/scanline`.

### Submission Steps (When Ready)
1. Check current OSC contributor docs at `https://oscwii.org/` / `https://github.com/OpenShopChannel` (and their Discord `#submissions` channel if they use the automated manifest PR flow).
2. Fork the OSC packages repo and add the package JSON entry pointing to `joeltco/scanline` latest release (`Scanline-*-SD.zip`), `icon.png`, `meta.xml`, category, and GPLv2 license.
3. Run OSC's validator/CI check on the PR to confirm ZIP structure, `meta.xml` parsing, `128×48` icon, and `boot.dol` detection pass cleanly.
4. Open the PR with a brief description noting Scanline is a standalone 240p CRT Homebrew Channel launcher with zero NAND writes and zero bundled ROMs/BIOS.
