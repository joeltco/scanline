"""Build signed, create-only defaults from the reviewed source list."""
import json
from pathlib import Path

def files():
    return {s[9:]:Path(s).read_bytes() for s in Path('scripts/inputs.txt').read_text().splitlines()
            if s.startswith('defaults/') and s!='defaults/catalog.tsv'}

def folders():
    dirs = {"menu240/thumbs/cache", "codes", "apps/menu240/scripts", "apps/menu240/notices"}
    for line in Path('defaults/catalog.tsv').read_text().splitlines():
        dirs.add('roms/pcfps/'+str(Path(line.split('\t')[0]).parent))
    for name,data in files().items():
        if name.endswith('/retroarch.cfg'):
            for line in data.decode('ascii').splitlines():
                if ' = "sd:/' in line:
                    path = line.split('sd:/')[1].rstrip('"')
                    if not path.endswith('.cfg'):
                        dirs.add(path)
    dirs.update("roms/"+s for s in "a2600 a5200 a7800 gamegear lynx msx msx2 nes ngp/Color ngp/Mono pce sgx sms wsc".split())
    dirs.update("patches/"+s for s in "nes fds snes gb gbc gba genesis sms gamegear pce sgx ngp ngpc wsc a2600 a5200 a7800 lynx msx msx2".split())
    dirs.update("roms/arcade/"+prefix+s for prefix in ("","TATE/") for s in ("classic","cps1","cps2","mame"))
    dirs.update("roms/arcade/neogeo fceugx/roms/NES fceugx/roms/FDS snes9xgx/roms vbagx/roms/GB vbagx/roms/GBC/Licensed vbagx/roms/GBA wiisxrx/isos".split())
    dirs.add("genplus/roms/Sega CD")
    dirs.update("fceugx/roms/NES/"+d for d in ("US","Europe","Japan","Revisions"))
    dirs.update("menu240/exact/"+d for d in list(dirs)
                if d.startswith(("fceugx/", "snes9xgx/", "vbagx/")))
    dirs.update(("roms/gamegear/GGMS-192", "roms/gamegear/GGMS-224",
                 "roms/pcfps/duke3d/music", "roms/pcfps/sw/music"))
    dirs.update("roms/"+d+"/.extras" for d in
                "a2600 a5200 a7800 gamegear lynx msx msx2 ngp/Mono ngp/Color pce sgx sms wsc".split())
    dirs.update(("roms/lynx/.extras/raw", "genplus/bios", "wiisxrx/bios",
                 "menu240/arcade/system/mame2003-plus"))
    for profile in ("msx", "msx2"):
        dirs.update(f"menu240/{profile}/system/"+d for d in
                    ("Databases", "Machines/"+profile.upper(), "Machines/Shared Roms"))
    # Explicit parent entries also give the signed updater mkdir order.
    for name in list(dirs) + list(files()):
        dirs.update(str(p) for p in Path(name).parents if str(p) != ".")
    return sorted(dirs)

if __name__=='__main__':
    rows = [line.split('\t') for line in Path('defaults/catalog.tsv').read_text().splitlines()]
    entries = files()
    dirs = folders()
    with open('source/fps_defaults.h','w') as out:
        print('static const char *const fps_dirs[] = {',file=out)
        for d in dirs:
            print(json.dumps('sd:/'+d)+',',file=out)
        print('};\nstatic const struct { const char *path, *data; size_t size; } fps_defaults[] = {',file=out)
        for name,data in entries.items():
            if name.endswith('.wav'):
                continue
            if name.endswith('.png'):
                # C string escapes keep embedded NUL bytes in the bezel artwork.
                literal = '\n'.join('"' + ''.join(f'\\x{v:02x}' for v in data[i:i+32]) + '"'
                                    for i in range(0, len(data), 32))
            else:
                literal = json.dumps(data.decode('ascii'))
            print('{' + json.dumps('sd:/'+name) + ',' + literal + ',' + str(len(data)) + '},', file=out)
        print('};\nstatic const struct { const char *path, *title; } catalog[] = {',file=out)
        for path,title in rows:
            print('{'+json.dumps(path)+','+json.dumps(title)+'},',file=out)
        print('};',file=out)
