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
    'apps/retroarch-a2600/stella2014_libretro_wii.dol': '9602670d88c8ab78c9667bcd5b5f02be858ad590ae01e1f910be4bb78b1ff328',
    'apps/retroarch-a5200/atari800_libretro_wii.dol': 'f2c58763fa0f1209149b46b54bff2725c121b692dc8183d367f70faa92c593d7',
    'apps/retroarch-a7800/prosystem_libretro_wii.dol': '086ca628736f21e708111ab638bd5da668e43f7e6a326120851f456eb9eb1055',
    'apps/retroarch-arcade-tate/fbalpha2012_cps1_libretro_wii.dol': '894743b54ad8bf1ff62a621dc8976086908bba433af4b6bc71dcafe0e810ffb8',
    'apps/retroarch-arcade-tate/fbalpha2012_cps2_libretro_wii.dol': '09d6bd76c0dc3483b2b964d3c30e926a0dc0fb936dba10b60d683c82ef18a4ef',
    'apps/retroarch-arcade-tate/fbalpha2012_libretro_wii.dol': 'bc57d17dc4d44cb3d566cd37cfe84bd2164acdb8e69859c184c926c8ae54b2f4',
    'apps/retroarch-arcade-tate/mame2003_plus_libretro_wii.dol': '5fc4a422477fd8c226c56a4a5aed25d3b137f6b8d0c0b8de65e35f42d055e5c0',
    'apps/retroarch-arcade/fbalpha2012_cps1_libretro_wii.dol': '894743b54ad8bf1ff62a621dc8976086908bba433af4b6bc71dcafe0e810ffb8',
    'apps/retroarch-arcade/fbalpha2012_cps2_libretro_wii.dol': '09d6bd76c0dc3483b2b964d3c30e926a0dc0fb936dba10b60d683c82ef18a4ef',
    'apps/retroarch-arcade/fbalpha2012_libretro_wii.dol': 'bc57d17dc4d44cb3d566cd37cfe84bd2164acdb8e69859c184c926c8ae54b2f4',
    'apps/retroarch-arcade/fbalpha2012_neogeo_libretro_wii.dol': 'c8f1abbf627ec47ad107a4c5b45a15d2cf3c7bb75e1e1c53c28f3838dfcec5ff',
    'apps/retroarch-arcade/mame2003_plus_libretro_wii.dol': '5fc4a422477fd8c226c56a4a5aed25d3b137f6b8d0c0b8de65e35f42d055e5c0',
    'apps/retroarch-gamegear/genesis_plus_gx_libretro_wii.dol': 'cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086',
    'apps/retroarch-lynx/handy_libretro_wii.dol': '81234ba783bf6dc80b6b822883b8d793c5ad47c9ce4487fc0e70412e29e4c196',
    'apps/retroarch-msx/bluemsx_libretro_wii.dol': '664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a',
    'apps/retroarch-msx2/bluemsx_libretro_wii.dol': '664bf9243906bde51c01225bbeefe7d6e09bc8383b0ee3e5a01fea7e9b5bc04a',
    'apps/retroarch-ngp/mednafen_ngp_libretro_wii.dol': '4cfcfc8c8dc82d8c4483455e868efb04ceccea3c1a686794debd9be2b901dd1f',
    'apps/retroarch-pce/mednafen_supergrafx_libretro_wii.dol': '9324df03f5b3d85a839747a1c6fbc994be6689c6fda028159d98130bf4d74898',
    'apps/retroarch-pcfps/ecwolf_libretro_wii.dol': 'e46f040e2a3acaec982296b4a15e4df02074001e90cf9b7668c59839bc1f4902',
    'apps/retroarch-pcfps/eduke32_libretro_wii.dol': '182850eac1c317c504d352dfa3aa359d830bfd76d0a6de7330d3b27211dd37de',
    'apps/retroarch-pcfps/nblood_libretro_wii.dol': '30ca96147c1b955e72178edd15d51542763d30243cb5585f8d4abbdec4da7186',
    'apps/retroarch-pcfps/prboom_libretro_wii.dol': '5d4c80f676b201846cbfadba3df856a3946e1297c6d8d4b65d3e0536ae91bca2',
    'apps/retroarch-pcfps/tyrquake_libretro_wii.dol': '0ae048bf1a74128aea3df1fb658e3dfb6a652b5fccde5df5123f33c6210a5b33',
    'apps/retroarch-pcfps/voidsw_libretro_wii.dol': '33b91cb13996cc5a019951eedf53e8156de60be347765659a6b37348b791b0ed',
    'apps/retroarch-sms/genesis_plus_gx_libretro_wii.dol': 'cf47a37d81daabc1c67ed09e35dda781073744dd58cccebc1a4ed33fc8b65086',
    'apps/retroarch-wsc/mednafen_wswan_libretro_wii.dol': '6bf0846a286d4285b04341181468ab52ccb28f65495883c36f6cd9810e067371',
    'apps/snes9xgx/boot.dol': '7c37a9f010ae256af5aef73647a51f721df8f439f7d0f53a864ff49b79d27156',
    'apps/vbagx/boot.dol': '6bd9fc670540f1f1bcb3cf15354702d83b645dde89d2f0ef25f51ae24bbd9940',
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
