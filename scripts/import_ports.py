"""Copy matching, locally owned ports from a backup to a fresh Scanline card."""
from hashlib import sha256
from pathlib import Path
import argparse
import tempfile
import os

PORTS = {
    'apps/WiiStation_Ver3.2/boot.dol': '2557e337c08eb8085deb8e8499df03c8f2a355ccb71d62fa7c2596cff93e6cc7',
    'apps/fceugx/boot.dol': '06348038bb0ade86e2eb383c1fcd217dea864fe8bd39c579e57d58a68f64f3b1',
    'apps/genplus-gx/boot.dol': '07626429c0fee2fd40e7d2f06b9d15cda8deebdf74fd32389c012fe80866db69',
    'apps/menu240/gecko-boot.dol': '538a5bb5a09d250527a1cfa032c59568f6558448e2f523d793be53504e060210',
    'apps/retroarch-a2600/stella2014_libretro_wii.dol': '0143d0475de7844ba81de937d0b6410194435a2150f1c946ebf08a7322adb743',
    'apps/retroarch-a5200/atari800_libretro_wii.dol': 'f2c58763fa0f1209149b46b54bff2725c121b692dc8183d367f70faa92c593d7',
    'apps/retroarch-a7800/prosystem_libretro_wii.dol': '086ca628736f21e708111ab638bd5da668e43f7e6a326120851f456eb9eb1055',
    'apps/retroarch-arcade-tate/fbalpha2012_cps1_libretro_wii.dol': 'ca3561d3b9fe23cd5be0c3cfc584e88a47b96ca501606ceffab5afbc847053bb',
    'apps/retroarch-arcade-tate/fbalpha2012_cps2_libretro_wii.dol': '4ffdef20717104542a4d42b895f263a457ce8848d1e4299764ab070e68aedb6f',
    'apps/retroarch-arcade-tate/fbalpha2012_libretro_wii.dol': '98648cfbd282b524875cbbbface73c13b23e446f9a7ea7bbafc73105e13fbc6a',
    'apps/retroarch-arcade-tate/mame2003_plus_libretro_wii.dol': '3f78c92eab557b42b2f49e3d3334b8f642ac1f448852c05f6a90f6166834e904',
    'apps/retroarch-arcade/fbalpha2012_cps1_libretro_wii.dol': 'ca3561d3b9fe23cd5be0c3cfc584e88a47b96ca501606ceffab5afbc847053bb',
    'apps/retroarch-arcade/fbalpha2012_cps2_libretro_wii.dol': '4ffdef20717104542a4d42b895f263a457ce8848d1e4299764ab070e68aedb6f',
    'apps/retroarch-arcade/fbalpha2012_libretro_wii.dol': '98648cfbd282b524875cbbbface73c13b23e446f9a7ea7bbafc73105e13fbc6a',
    'apps/retroarch-arcade/fbalpha2012_neogeo_libretro_wii.dol': '238cad1cbe5b172f1387ff07a8615ac00932c1e975f4dd18ac4703fe04b8d07c',
    'apps/retroarch-arcade/mame2003_plus_libretro_wii.dol': '3f78c92eab557b42b2f49e3d3334b8f642ac1f448852c05f6a90f6166834e904',
    'apps/retroarch-gamegear/genesis_plus_gx_libretro_wii.dol': '36fad7302ee2f4569fc3b4882b3348a3127a51b3f8eb3c95ffe8f9f4408a81ed',
    'apps/retroarch-lynx/handy_libretro_wii.dol': '81234ba783bf6dc80b6b822883b8d793c5ad47c9ce4487fc0e70412e29e4c196',
    'apps/retroarch-msx/bluemsx_libretro_wii.dol': '6a44fcc29ea7bedf1851606d8364aa6e42d1dcbf88de87bcb02ecae7785f3560',
    'apps/retroarch-msx2/bluemsx_libretro_wii.dol': '6a44fcc29ea7bedf1851606d8364aa6e42d1dcbf88de87bcb02ecae7785f3560',
    'apps/retroarch-ngp/mednafen_ngp_libretro_wii.dol': '4cfcfc8c8dc82d8c4483455e868efb04ceccea3c1a686794debd9be2b901dd1f',
    'apps/retroarch-pce/mednafen_supergrafx_libretro_wii.dol': '9324df03f5b3d85a839747a1c6fbc994be6689c6fda028159d98130bf4d74898',
    'apps/retroarch-pcfps/ecwolf_libretro_wii.dol': 'e46f040e2a3acaec982296b4a15e4df02074001e90cf9b7668c59839bc1f4902',
    'apps/retroarch-pcfps/eduke32_libretro_wii.dol': 'd0dd748071905c97e6d9225f8b5bdef1c6cb57a6f8f7d85b94652b7f63dd5b6b',
    'apps/retroarch-pcfps/nblood_libretro_wii.dol': 'feaba51f608898259381187ccc56471364c9fa52fcdf413d7d0a600deeba1db1',
    'apps/retroarch-pcfps/prboom_libretro_wii.dol': '5d4c80f676b201846cbfadba3df856a3946e1297c6d8d4b65d3e0536ae91bca2',
    'apps/retroarch-pcfps/tyrquake_libretro_wii.dol': '0ae048bf1a74128aea3df1fb658e3dfb6a652b5fccde5df5123f33c6210a5b33',
    'apps/retroarch-pcfps/voidsw_libretro_wii.dol': 'ca85c649e3ee5e3627995d37a02683a11cf607b63b65b8f7ac56d0a9b8335bd0',
    'apps/retroarch-sms/genesis_plus_gx_libretro_wii.dol': '36fad7302ee2f4569fc3b4882b3348a3127a51b3f8eb3c95ffe8f9f4408a81ed',
    'apps/retroarch-wsc/mednafen_wswan_libretro_wii.dol': '6bf0846a286d4285b04341181468ab52ccb28f65495883c36f6cd9810e067371',
    'apps/snes9xgx/boot.dol': '7c37a9f010ae256af5aef73647a51f721df8f439f7d0f53a864ff49b79d27156',
    'apps/vbagx/boot.dol': 'e9c3988a3284f2f3e33170d32fc532fe66549d99643d01a61ec046a4570ff69a',
}

def inside(root, relative):
    target = root / relative
    if target.resolve() != target:
        raise ValueError(f"Refusing symbolic link in {target}")
    return target

def import_ports(source, card):
    source, card = source.resolve(), card.resolve()
    if source == card or not inside(card, "apps/menu240/factory.sig").is_file():
        raise ValueError("Choose a separate card with Scanline already extracted")
    copied = 0
    for path, digest in PORTS.items():
        src, dst = inside(source, path), inside(card, path)
        if not src.is_file():
            continue
        if dst.exists():
            print("Kept existing", path)
            continue
        if src.stat().st_size > 32*1024*1024 or sha256(src.read_bytes()).hexdigest() != digest:
            print("Skipped unknown build", path)
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=dst.parent, delete=False) as f:
            tmp = Path(f.name)
            try:
                f.write(src.read_bytes())
                f.flush()
                os.fsync(f.fileno())
                f.close()
                if sha256(tmp.read_bytes()).hexdigest() != digest:
                    raise IOError(f"Verification failed for {path}")
                if not dst.exists():
                    tmp.rename(dst)
                    copied += 1
                    print("Imported", path)
            finally:
                tmp.unlink(missing_ok=True)
    return copied

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path)
    parser.add_argument("card", type=Path)
    args = parser.parse_args()
    print(import_ports(args.backup, args.card), "ports imported")
