"""Read-only placement check for the supplied profiles. No firmware is read."""
from pathlib import Path
import sys

def locations():
    yield from ('fceugx/disksys.rom', 'genplus/bios/bios_MD.bin',
                'menu240/lynx/system/lynxboot.img', 'menu240/a5200/system/5200.rom',
                'menu240/gamegear/system/bios.gg', 'roms/arcade/neogeo/neogeo.zip')
    for region in 'UEJ':
        yield f'genplus/bios/bios_CD_{region}.bin'
        yield f'menu240/sms/system/bios_{region}.sms'
    for region in 'UE':
        yield f'menu240/a7800/system/7800 BIOS ({region}).rom'
    for series in ('100','550'):
        for region in range(3):
            yield f'wiisxrx/bios/SCPH{series}{region}.BIN'
    for profile, names in [('msx','MSX PHILIPSDISK'),
                           ('msx2','MSX2 MSX2EXT MSX2PMUS MOONSOUND PHILIPSDISK XBASIC2')]:
        base = f'menu240/{profile}/system/'
        yield base+'Databases/msxromdb.xml'
        yield base+'Machines/'+profile.upper()+'/config.ini'
        for name in names.split():
            yield base+'Machines/Shared Roms/'+name+'.rom'

def detected(root):
    return {p for p in locations() if (root/p).is_file() and (root/p).stat().st_size}

if __name__ == '__main__':
    if len(sys.argv)!=2 or not Path(sys.argv[1]).is_dir():
        sys.exit('Usage: python3 check_bios.py CARD_ROOT')
    found = detected(Path(sys.argv[1]))
    print('Default paths only. Optional and regional alternatives included.')
    print('Checks nonempty files, not authenticity or game compatibility.')
    for path in locations():
        print('Found ' if path in found else 'Absent', path)
