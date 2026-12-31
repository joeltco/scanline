<div align="center">

<img src="docs/icon.png" alt="Scanline for Wii" width="256">

# Scanline for Nintendo Wii

**Native 240p CRT Retro Launcher & Online Netplay for Homebrew Channel**

[![Latest Release](https://img.shields.io/github/v/release/joeltco/scanline?style=for-the-badge&color=f5b04b&label=Download)](https://github.com/joeltco/scanline/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Nintendo%20Wii%20(HBC)-5ed6f5?style=for-the-badge)](#quick-start)
[![Video](https://img.shields.io/badge/Video-NTSC%20240p%20Deflicker--Off-52e288?style=for-the-badge)](#highlights)
[![License](https://img.shields.io/badge/License-GPLv2-b28aff?style=for-the-badge)](LICENSE)

<h3>
  <a href="https://github.com/joeltco/scanline/releases/latest"><strong>⬇ Download Latest (Scanline-SD.zip)</strong></a>
  &nbsp;&nbsp;•&nbsp;&nbsp;
  <a href="https://joeltco.github.io/scanline/"><strong>🌐 Website &amp; Gallery</strong></a>
  &nbsp;&nbsp;•&nbsp;&nbsp;
  <a href="#quick-start"><strong>📖 Quick Start</strong></a>
</h3>

*Standalone Homebrew Channel app — zero NAND writes, zero ROMs or BIOS included.*

</div>

---

## Screenshots

All screenshots below are direct 240p captures (integer 2× nearest-neighbor for crisp viewing).

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/title-screen.png" alt="Scanline 240p Silent Title Screen" width="100%"><br>
      <sub><strong>Native 240p Silent Title Screen</strong> — NTSC 240p, deflicker-off, 16px CRT safe area</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/main-menu.png" alt="Scanline Games Menu" width="100%"><br>
      <sub><strong>Games Launcher</strong> — NES, FDS, SNES, GB/GBC/GBA, Genesis, Sega CD, SMS/GG, PS1, WiiWare 240p, Arcade, PC FPS</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/online-lobby-horiz.png" alt="Scanline Online Netplay Lobby" width="100%"><br>
      <sub><strong>Scanline Online Netplay</strong> — NES, SNES, Genesis, Arcade &amp; TATE rooms with SHA-256 ROM match</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/mod-picker.png" alt="Scanline .ips/.bps Mod Picker" width="100%"><br>
      <sub><strong>.IPS / .BPS Mod Picker</strong> — Soft-patch ROM hacks &amp; translations in RAM offline or online</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/online-lobby-tate.png" alt="Rotated 90-degree TATE Online Lobby" width="75%"><br>
      <sub><strong>Rotated 90° TATE Online Lobby</strong> — Native 240×320 portrait UI for vertical CRT shmups</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/tate-waiting-room.png" alt="Rotated 90-degree TATE Waiting Room" width="75%"><br>
      <sub><strong>90° TATE Waiting Room</strong> — 4-character room codes, ping bars, and SHA-256 verification</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/game-action-menu.png" alt="Game Action Menu — Play, Mods, Play Online" width="100%"><br>
      <sub><strong>Per-Game Action Menu</strong> — Launch clean, pick a mod, or jump straight into locked-game PLAY ONLINE</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/engines-downloader.png" alt="Download Missing Engines Modal" width="100%"><br>
      <sub><strong>31 Auto-Installing Engines</strong> — Download &amp; SHA-256 verify emulators right on your Wii over TLS 1.2</sub>
    </td>
  </tr>
</table>

---

## Highlights

- **True 240p NTSC CRT Output (`DF:OFF`)**: Every menu, launcher screen, and emulator profile runs in true 240p progressive NTSC with the Wii deflicker filter turned off, strict 16px overscan safe area, and exact **1:1 224-in-240** arcade vertical centering.
- **Scanline Online Netplay (NES, SNES, Genesis, Arcade + TATE)**: Browse live rooms, host directly from any game with **locked-game PLAY ONLINE setup** (no re-picking your ROM), join via 4-character room code, and verify matching ROMs by SHA-256 across 8 netplay-enabled Wii emulator DOLs.
- **Rotated 90° TATE Mode**: Dedicated vertical portrait UI (`240×320`) for TATE-only online lobbies, waiting rooms, and vertical arcade shmups on rotated CRTs.
- **`.ips` / `.bps` Mod Picker (Offline & Online)**: Keep clean base ROMs and drop `.ips` or `.bps` translations and ROM hacks into `sd:/patches/<system>/`. Scanline soft-patches in RAM without touching your original ROMs, and supports modded online lobbies.
- **31 Auto-Installing Engines on Wii**: Open **System → Download Missing Engines** to fetch and verify 26 Scanline custom engine destinations (22 unique SHA-256 pinned DOLs, including 8 netplay builds and clean-room MIT/BSD Build-FPS engines) plus upstream Libretro Buildbot Wii cores over BearSSL TLS 1.2.
- **Automatic Signed Updates with Trial Rollback**: Non-blocking P-256 cryptographically signed updates directly from `joeltco/scanline` over TLS 1.2, with automatic fallback to the last working signed build if a trial update is not confirmed.
- **Universal IOS58 Controller Support**: Works with Wii Remote, Classic Controller, GameCube Controller, and standard USB gamepads via IOS58.
- **Standalone Homebrew Channel App — Zero NAND Writes**: Extract `Scanline-2.4.2-SD.zip` to a FAT32 SD card and launch from Homebrew Channel. No cIOS install, no channel install, and no NAND modifications required.
- **Fast Unlimited ROM Scanning**: Scans thousands of ROMs cleanly across all systems with lazy on-demand SHA-256 indexing.

---

## Controls

| Action | Wii Remote / Classic | GameCube | USB Pad |
| --- | --- | --- | --- |
| Navigate | D-Pad | D-Pad / Stick | D-Pad / Stick |
| Open / Select | `A` | `A` | Primary (`A`) |
| Back / Silent Title Screen (at root) | `B` | `B` | Secondary (`B`) |
| Switch Games ↔ System | `-` (Minus) | `Z` | `Select` / `Back` |
| Page Left / Right | `Left` / `Right` | `Left` / `Right` | `Left` / `Right` |

---

## Quick start

**Download only `Scanline-2.4.2-SD.zip`** from the [Latest Release Assets list](https://github.com/joeltco/scanline/releases/latest).
Skip GitHub's Source code (zip/tar.gz), the green Code button, the source
ZIP and individual update files. The SD ZIP has everything for the menu.

You need a Wii with the Homebrew Channel already installed, a Wii Remote,
a writable FAT32 SD card and a TV or converter that accepts NTSC 240p.
The menu works offline. No settings file or channel installation is needed.

1. Back up the card to your computer. If you already have `apps/menu240`
   or a `menu240` settings folder, stop and see [Updates](#updates) below.
2. On a fresh card, extract the entire SD ZIP to the card root.
   You should see `apps`, `codes`, `menu240`, `patches`, `roms` and console folders.
   Check for `apps/menu240/boot.dol`, `factory.dol` and `factory.sig`.
   Never replace an existing folder or file.
   Open `FOLDERS.txt` at the card root for game and BIOS paths.

       SD card
       |-- apps/menu240/
       |   |-- boot.dol
       |   |-- factory.dol
       |   |-- factory.sig
       |   |-- gecko-boot.dol
       |   |-- icon.png
       |   `-- meta.xml
       |-- codes/
       |-- menu240/
       |-- patches/
       |-- roms/
       `-- FOLDERS.txt

3. Safely eject the card. With the Wii off, insert it and turn on the Wii.
   Open the Homebrew Channel, select **Scanline**, then choose **Load**.
   At `PRESS ANY BUTTON`, tap `A`. Use the D-pad to move, `A` to open, `B` to
   return (or return to the silent Title Screen from the root menu), and
   Select (Wiimote/Classic Minus, GameCube Z, or USB Select/Back) to
   switch between Games and System.

## WiiWare 240p

`Games > WiiWare 240p` supports these US base channels only.

    WR9E  Mega Man 9
    WRXE  Mega Man 10
    WF4E  Final Fantasy IV The After Years

Each needs the matching revision installed on this Wii with its ticket
and working IOS251 with Xbox fakemote. Scanline's clean-room GPLv2
helper is bundled right in `Scanline-2.4.2-SD.zip` at
`sd:/apps/menu240/gecko-boot.dol` (SHA-256:
`538a5bb5a09d250527a1cfa032c59568f6558448e2f523d793be53504e060210`) so
WiiWare 240p GCT launching works out of the box. No games, NAND or IOS
are included or installed. HOME pauses. Confirm Exit to Scanline to quit.

The signed menu includes all three 240p, deflicker-off and nearest
filter lists. At startup and before launch it creates missing files at
`sd:/codes/ID.gct` and checks exact bytes. No patch download is needed.
If a GCT conflicts, back it up and move it out of `codes` while the Wii
is off. Restart to recreate the missing file. Check free space and the
write lock on errors. The menu blocks unknown helpers and conflicting
codes. The helper rejects missing channels, other revisions and IOS251
failures. There is no stock video fallback.

## PC shooters and other emulators

The menu includes configuration profiles, folders and menu music
(`menu240/bgm.wav`, with the Title Screen always silent). It does not contain
the emulator programs, game files, BIOS, artwork or saves. A game
appearing in the list means its entry file was found. It can still need
a program or additional data. Use compatible Wii ports with 240p output
and filtering off. Generic builds may lack the pause menu or return path.

## Download Missing Engines (GitHub HTTPS + Libretro Buildbot)

Open **System > Download Missing Engines** on your Wii to automatically
download and verify Wii emulator engines over strict BearSSL TLS 1.2:
- **26 custom Scanline destinations (22 unique DOLs)** (including netplay-enabled
  **FCEUGX**, **SNES9XGX**, **GenPlusGX**, all 5 clean-room MIT **Arcade + TATE**
  netplay DOLs with exact 1:1 224-in-240 centering, and clean-room MIT/BSD Build-FPS
  builds **EDuke32**, **NBlood**, and **VoidSW** with zero RetroArch code and zero
  `nblood.pk3`) download from public GitHub release assets
  (`https://github.com/joeltco/scanline/releases/download/v2.4.2/<sha256>.dol`)
  with exact SHA-256 pinning and Scanline's custom pause/return controls.
- **Upstream RetroArch cores** (MSX/MSX2, SMS/Game Gear, and Atari 2600) download
  directly at runtime from `https://buildbot.libretro.com/nightly/nintendo/wii/latest/*.dol.zip`,
  are safely extracted with ZIP path/size/CRC-32 and Wii DOL header checks,
  receive all Scanline 240p/deflicker-off configs automatically, and use
  stock RetroArch Wii controls. Sibling destinations (TATE Arcade, MSX2, SMS)
  copy locally from SD so each core downloads only once.
- Existing files are never overwritten, and any unavailable upstream
  buildbot core (e.g. `mame2003_plus` when absent from Wii nightlies)
  is cleanly skipped. Players supply only their own games and BIOS.

Already have the matching Scanline programs on a personal SD backup?
On a computer with Python 3.10 or later, open `apps/menu240/scripts` on the
fresh card and run this command with the two paths changed to your own.

    python3 import_ports.py "/path/to/backup" "/path/to/new/card"

It recognizes 31 emulator and port builds and the optional Gecko helper
by SHA-256. It copies only matching programs to empty destinations.
It skips unknown builds and existing files. It never copies games, saves,
settings or firmware. Keep your backup. Only use programs you may use.

For DOS / PC FPS, place programs in `apps/retroarch-pcfps`. Each filename
is the engine name below followed by `_libretro_wii.dol`. For example,
Blood uses `nblood_libretro_wii.dol`. Copy your own unpacked game files
under `roms/pcfps` using the folders below. On FAT32 letter case is ignored.

  prboom    prboom/DOOM.WAD, DOOM2.WAD, TNT.WAD, PLUTONIA.WAD,
            HERETIC.WAD or HEXEN.WAD. For expansions add sigil.wad
            beside DOOM.WAD, nerve.wad beside DOOM2.WAD or HEXDD.WAD
            beside HEXEN.WAD. Keep the supplied .m3u files.
  tyrquake  quake/id1/pak0.pak and pak1.pak for full Quake.
            Add hipnotic/pak0.pak or rogue/pak0.pak under quake.
  ecwolf    wolf3d/wl6 for Wolfenstein 3D. Put Spear of Destiny in
            wolf3d/sod and its mission packs in wolf3d/sd2 and sd3.
            Each needs audiohed, audiot, gamemaps, maphead, vgadict,
            vgagraph, vgahead and vswap with .wl6 or .sod extensions.
  nblood    blood/BLOOD.INI, BLOOD.RFF, SOUNDS.RFF, GUI.RFF,
            SURFACE.DAT, VOXEL.DAT, and TILES000.ART through TILES017.ART
            (nblood.pk3 is not required). For Cryptic Passage
            add CRYPTIC.INI, CP01.MAP through CP09.MAP, CPSL.MAP,
            CPBB01.MAP through CPBB04.MAP, CPART07.AR_ and CPART15.AR_.
  eduke32   duke3d/DUKE3D.GRP. Keep DUKE.RTS and music alongside it.
  voidsw    sw/SW.GRP. Keep SW.RTS and music alongside it.

Open DOS / PC FPS again to rescan. No title list is required. Existing
`menu240/pcfps-titles.tsv` entries take priority. The matching ports use
32 kHz audio and `menu240/pcfps/saves` and states. Some engines only offer
in-game saves. On GameCube press Start and Z together to pause. Choose
Return to Menu240, then A to confirm or B to cancel. Save before exiting.
For arcade sets, use `roms/arcade/cps1`, `cps2`, `classic`, `mame` or `neogeo`.
For vertical games use the matching subfolder under `roms/arcade/TATE`
except `neogeo`. Without a custom title map, ZIP names become titles.
Keep required parent sets beside games. For Game Boy Color use
`vbagx/roms/GBC/Licensed`. For translations and ROM mods, place your own
`.ips` or `.bps` patches in `patches/<system>/` (such as `patches/nes`,
`patches/fds`, `patches/snes`, `patches/gbc` or `patches/genesis`) instead of
separate Translations ROM folders, then open the game action menu
and choose **MODS**.

The signed menu creates missing folders and profiles at startup. It keeps
existing settings, remaps, playlists and saves. Back up before updating.

## Your first game

Console names and folders appear even on an empty card. No games are
included. If `CHECK ROM FOLDER` appears, verify the folder and card. Press B to go back.

### Download Missing Thumbnails

Scanline shows title screens above gameplay on the right, or side by
side on a rotated TATE screen. On opening the first populated supported
game list, choose Download or Skip. `System > Download Missing Thumbnails`
offers the same action at any time. Back cancels. Repeat to resume.

Download scans supported consoles and both arcade views on this SD.
Only matching missing slots request images. The HTTPS server at
`thumbnails.libretro.com` sees your IP and each requested system, title
and image type. Many matches can reveal much of your collection. No
games, paths, hashes or library file are sent. WiiLink pauses during
downloads. Allow at least 1 MiB free plus space for each 9,136-byte
image and FAT allocation. Check Wi-Fi and the Wii date if offline.

Use exact Libretro names including region, for example `Super Mario Bros. (World).nes`.
Untagged names try a single unambiguous common region. Arcade ZIPs use a limited
parent ID table including `galaga`, `pacman` and `1942`. Unknown clones, unmatched
names, PC FPS, WiiWare and homebrew stay local. Missing images keep placeholders.
Existing M24T packs under `menu240/thumbs` take priority. The cache subfolder holds
only downloaded images. Delete that cache to reclaim space. Remove
`menu240/art-offered` to show the initial question again.

Libretro documents playlist and individual downloads at
https://docs.libretro.com/guides/roms-playlists-thumbnails/
and naming at https://github.com/libretro-thumbnails/libretro-thumbnails
Checked 2026-12-29. This optional client uses serial individual GETs
with a one-second gap and stops on service errors. No separate grant
to redistribute images was found. Use only images you have permission
to use. No game artwork is supplied. Service availability may change.

To try NES, power down before removing the card. Install FCE
Ultra GX via **System > Download Missing Engines** (or separately) and add a
compatible game you have permission to use.
Here is an example of both paths, starting at the top of the card.

    apps/fceugx/boot.dol
    fceugx/roms/NES/Game.nes

Keep the emulator separate from Scanline. Eject, reinsert and launch
Scanline again. Open Nintendo (NES) and look for Game. An empty list?
Check the spelling, file extension and folder depth. A listed game still
needs its emulator to run. Game video settings depend on the emulator.

To leave, go to System and choose Homebrew Channel or Wii Menu. Follow
the prompts. The initial PIN is `0000`. Use `System > Change PIN` to change it.

## Start Scanline when I turn on my Wii (optional)

Already starts on power-up? Keep your setup. Otherwise the default is
Homebrew Channel. Scanline cannot detect or configure Priiloader for you.

Only continue on an original Wii with Priiloader 0.10.0 already working.
Test Scanline from Homebrew Channel first. From power off, hold RESET
while turning on the Wii until Priiloader opens. Use your usual password.
If absent, locked, unfamiliar or different, stop and use Homebrew Channel.

1. Photograph Settings. Keep Return to, protections and all other options
   unchanged. If Installed File already launches Scanline, skip to step 3.
   If another file or forwarder is installed, or you are unsure the slot
   is empty, stop. The SD app list does not show what occupies the slot.
2. Only with an empty slot and stable power, open Load/Install File.
   Highlight the SD Scanline entry (`apps/menu240/boot.dol`). A immediately
   writes the loader to Wii memory and can overwrite an existing file.
   Press B to cancel or A only if you want this. After a successful install,
   press B and try Installed File from the main menu. If it fails, stop.
   Reopen Priiloader with RESET.
3. Only if you want Scanline instead of your current startup, open Settings.
   Use left/right to set Autoboot to Installed File. Select save settings,
   press A and check for done. Power cycle with the SD inserted. Keep the
   card and signed files in place. Return to may also follow Autoboot.

**Recovery and undo, even with a blank screen or missing card:**
Hold RESET at power-on. Choose System Menu for one boot. To undo, restore
the photographed Autoboot value and save. Only if you filled an empty slot
and nothing else uses it, `Load/Install File > 2` deletes that installed copy.
Never delete an existing forwarder. Removing the SD alone cannot undo this.

## If something looks wrong

- Missing icon or app? Check the SD card is selected in Homebrew Channel.
  Look for `apps/menu240/boot.dol` directly on the card. Move the inner
  `menu240` folder out of any `Scanline-2.4.2-SD` or `apps/apps` wrapper.
  A ZIP left unopened on the card cannot launch.
- Menu fails to load? Keep `boot.dol`, `factory.dol` and `factory.sig` together
  from one release. Restore the matching set from backup if needed.
- Blank picture after Load? Check the whole video path supports NTSC
  240p, including any adapter or scaler. A 480p picture alone is no test.

## Updates

Keep your current installation, settings and saves. Back up the whole
card first. Never extract a fresh install over an existing installation.
Use a separate card to try this version if you already use `menu240`.

Connect the Wii to the internet, open **System > Check for Updates** and
review the verified version (default repository: `joeltco/scanline`). With
default controls, press `A` to install or `B` to cancel. Keep power on and
the card inserted. Restart only after `READY - RESTART TO TRY`. If
verification fails, keep your working copy and wait for a verified update.

After restarting, press a button at the Scanline title screen to keep
the trial. If the trial fails before that, restart again to return to
the previous signed version. Never edit slot files. The updater changes
the menu and supplies missing defaults. It leaves the original loader,
Homebrew Channel metadata, external programs and existing files in place.
Check the running version inside Scanline. The channel label may be older.

## Package contents

The SD ZIP includes the launcher, clean-room GPLv2 WiiWare 240p helper (`apps/menu240/gecko-boot.dol`), menu music (`menu240/bgm.wav`), profiles, playlists, local import script and documentation. Supply your own emulators (or install them on-Wii via **System > Download Missing Engines**) and your own games. The three WiiWare video patches are included. Artwork and console modifications are excluded.

## Source

Run `./build.sh` with Bash, Podman, Python 3 and Python cryptography. It validates the bundled source archives and uses the pinned devkitPPC image. Run `bash tests/run.sh` after extracting dependencies with the build script. The crash build identifier is generated at build time. The signing key is external. For a personal build, generate your own P-256 key pair, replace `release.pub` before building and sign using `scripts/sign.py` with a protected key outside the checkout. A loader accepts only images signed for its own public key.

## Credits & License

Scanline is released under the **GNU General Public License v2** ([LICENSE](LICENSE)). See [notices/](notices/) for third-party component licenses, BearSSL, libogc, FatFs, wiiuse, emulator credits, and distribution terms.

## Why setup stays manual

[Priiloader 0.10.0](https://github.com/DacoTaco/priiloader/releases/tag/0.10.0)
and the [upstream README](https://github.com/DacoTaco/priiloader/blob/c565dab546a80b8eab570405f585510c76e4e617/README.md)
describe boot choices. The [official helper](https://github.com/DacoTaco/priiloader/blob/c565dab546a80b8eab570405f585510c76e4e617/tools/LoadPriiloader/source/main.cpp)
can request the menu for one reboot. I found no supported external interface
to identify the installed target, back it up or persist a new autoboot choice.
The [file menu](https://github.com/DacoTaco/priiloader/blob/0.10.0/src/priiloader/source/main.cpp#L1552-L1711)
can delete the previous file before writing its replacement.
[Settings](https://github.com/DacoTaco/priiloader/blob/0.10.0/src/priiloader/source/main.cpp#L875-L957)
and [RESET at boot](https://github.com/DacoTaco/priiloader/blob/0.10.0/src/priiloader/source/main.cpp#L2521-L2523)
remain under the console owner's control. Scanline's [loader](bootstrap/main.c)
reads a [verified image](source/update.c) from [the SD app folder](source/update.h).
Installing `factory.dol` directly would skip that loader.

## Release checks

After signing, run `python3 scripts/package.py` from the project root.
It uses the reviewed source list in `scripts/inputs.txt`, generates the
three root codes, checks both archives and invokes `tests/release.py`.
Verify with `cd dist && sha256sum -c SHA256SUMS`. The two update assets
remain `scanline.dol` and `scanline.sig`. The signature covers the embedded
codes. The SD copies are compared against those bytes before each launch.

Host tests cover interruption, rollback, PIN handling, FPS discovery,
arcade folders, settings preservation and all three video lists.
Game tests require separately supplied ports and game data.

The optional integration test `bash tests/art.sh` uses the extracted
SD ZIP and invented empty game fixtures. It contacts Libretro for four
images, retrying missing slots up to twice. It needs host `libpng`,
`unzip` and the extracted BearSSL dependency. Keep the printed temporary
folder private. Live thumbnail availability varies. The menu retries
only on request. The bundled catalog contains name fingerprints from
public `libretro-thumbnails` Git trees. See `scripts/art_index.py` for the
input format and `source/catalog.h` for revisions.
