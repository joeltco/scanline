#!/usr/bin/env python3
"""Live integration harness: spawns the Stage 1 Node.js lobby server and runs
the compiled C Stage 2 client (online_client.c + ed25519.c + online_store.c)
against it over loopback HTTP."""

import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def free_udp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    http_port = free_port()
    udp_port = free_udp_port()

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        rom_dir = work / "sd:" / "roms" / "nes"
        rom_dir.mkdir(parents=True)
        rom_path = rom_dir / "Contra (USA).nes"
        rom_path.write_bytes(b"NES\x1a\x02\x01\x01\x00" + bytes(range(248)))

        snes_dir = work / "sd:" / "snes9xgx" / "roms"
        snes_dir.mkdir(parents=True)
        snes_body = bytes(((i * 37 + 13) & 0xFF) for i in range(8192))
        (snes_dir / "Super Mario World (USA).sfc").write_bytes(snes_body)
        # Same ROM with a 512-byte SMC copier header prepended
        copier_hdr = b"\x20\x00\x00\x00\x00\x00\x00\x00\xaa\xbb" + (b"\x00" * 502)
        (snes_dir / "Super Mario World (USA).smc").write_bytes(copier_hdr + snes_body)

        gen_dir = work / "sd:" / "genplus" / "roms"
        gen_dir.mkdir(parents=True)
        gen_linear = bytearray(((i * 29 + 7) & 0xFF) for i in range(16384))
        gen_linear[0x100:0x110] = b"SEGA GENESIS    "
        (gen_dir / "Sonic The Hedgehog 2 (World).md").write_bytes(bytes(gen_linear))
        # Same ROM encoded as 512B-headered + 16KB-interleaved .smd
        smd_hdr = bytearray(512)
        smd_hdr[0] = 1
        smd_hdr[1] = 0x03
        smd_hdr[8] = 0xAA
        smd_hdr[9] = 0xBB
        smd_blk = bytearray(16384)
        for i in range(8192):
            smd_blk[8192 + i] = gen_linear[i * 2]
            smd_blk[i] = gen_linear[i * 2 + 1]
        (gen_dir / "Sonic The Hedgehog 2 (World).smd").write_bytes(bytes(smd_hdr + smd_blk))

        # Synthetic Arcade Horizontal (CPS2 + Neo Geo + BIOS) & TATE (FBA2012 + MAME2003+) ZIPs
        arc_cps2 = work / "sd:" / "roms" / "arcade" / "cps2"
        arc_neo = work / "sd:" / "roms" / "arcade" / "neogeo"
        tate_classic = work / "sd:" / "roms" / "arcade" / "TATE" / "classic"
        tate_mame = work / "sd:" / "roms" / "arcade" / "TATE" / "mame"
        for d in (arc_cps2, arc_neo, tate_classic, tate_mame):
            d.mkdir(parents=True)

        def write_zip(path: Path, inner: str, data: bytes):
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_STORED) as zf:
                zf.writestr(inner, data)

        write_zip(arc_cps2 / "mvsc.zip", "mvsc.01", b"CPS2-MVSC-FIXTURE" * 64)
        write_zip(arc_neo / "mslug.zip", "201-p1.bin", b"NEOGEO-MSLUG-FIXTURE" * 64)
        write_zip(arc_neo / "neogeo.zip", "sp-s2.sp1", b"NEOGEO-BIOS-FIXTURE" * 16)
        write_zip(tate_classic / "ddonpach.zip", "b1.u27", b"TATE-DDP-FIXTURE" * 64)
        write_zip(tate_mame / "esprade.zip", "u41.bin", b"TATE-ESPRADE-FIXTURE" * 64)

        # Compile C loopback test binary with BearSSL + zlib + host network adapter
        bear = ROOT / "deps" / "bearssl-0.6"
        bin_path = work / "online_loopback"
        cmd = [
            "cc", "-O2", "-Wall", "-Werror", "-DONLINE_CLIENT_STANDALONE",
            f"-I{ROOT / 'tests' / 'net'}",
            f"-I{ROOT / 'source'}",
            f"-I{bear / 'inc'}",
            str(ROOT / "tests" / "online_loopback.c"),
            str(ROOT / "source" / "online_client.c"),
            str(ROOT / "source" / "online_store.c"),
            str(ROOT / "source" / "online_patch.c"),
            str(ROOT / "source" / "ed25519.c"),
            str(ROOT / "source" / "launch.c"),
            str(bear / "build" / "libbearssl.a"),
            "-lz",
            "-o", str(bin_path),
        ]
        subprocess.run(cmd, check=True)

        env = dict(
            os.environ,
            HTTP_HOST="127.0.0.1",
            HTTP_PORT=str(http_port),
            UDP_HOST="127.0.0.1",
            UDP_PORT=str(udp_port),
            RELAY_PUBLIC_HOST="127.0.0.1",
            DB_PATH=str(work / "online.db"),
        )
        srv = subprocess.Popen(
            ["node", str(ROOT / "server" / "src" / "index.mjs")],
            cwd=str(ROOT / "server"),
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            url = f"http://127.0.0.1:{http_port}"
            deadline = time.monotonic() + 10.0
            ready = False
            while time.monotonic() < deadline:
                if srv.poll() is not None:
                    out, err = srv.communicate(timeout=2)
                    raise RuntimeError(f"Server exited early: {out}\n{err}")
                try:
                    with urllib.request.urlopen(f"{url}/v1/health", timeout=1) as resp:
                        if resp.status == 200:
                            ready = True
                            break
                except Exception:
                    time.sleep(0.1)
            if not ready:
                raise RuntimeError("Stage 1 server did not become healthy in time")

            subprocess.run(
                [
                    str(bin_path),
                    url,
                    "sd:/roms/nes/Contra (USA).nes",
                    "sd:/snes9xgx/roms/Super Mario World (USA).sfc",
                    "sd:/snes9xgx/roms/Super Mario World (USA).smc",
                    "sd:/genplus/roms/Sonic The Hedgehog 2 (World).md",
                    "sd:/genplus/roms/Sonic The Hedgehog 2 (World).smd",
                    "sd:/roms/arcade/cps2/mvsc.zip",
                    "sd:/roms/arcade/neogeo/mslug.zip",
                    "sd:/roms/arcade/TATE/classic/ddonpach.zip",
                    "sd:/roms/arcade/TATE/mame/esprade.zip",
                ],
                cwd=str(work),
                check=True,
                timeout=30,
            )
        finally:
            srv.terminate()
            try:
                srv.wait(timeout=5)
            except subprocess.TimeoutExpired:
                srv.kill()
                srv.wait(timeout=2)


if __name__ == "__main__":
    main()
