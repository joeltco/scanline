"""Run from the repository root after packaging the signed SD archive."""
import hashlib
import struct
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

import sys
sys.path.insert(0, "scripts")
from video import video, targets
from defaults import files as defaults, folders
from engines import rows, PORTS, BUILDBOT_CORES, generate

app = 'apps/menu240/'
files = {
    'scripts/engines.py': 'scripts/engines.py',
    'scripts/check_bios.py': 'scripts/check_bios.py',
    'scripts/import_ports.py': 'scripts/import_ports.py',
    'boot.dol': 'boot.dol',
    'factory.dol': 'dist/scanline.dol',
    'factory.sig': 'dist/scanline.sig',
    'gecko-boot.dol': 'dist/gecko-boot.dol',
    'meta.xml': 'meta.xml',
    'icon.png': 'icon.png',
    'QUICKSTART.txt': 'QUICKSTART.txt',
    'LICENSE': 'LICENSE',
}
files.update({str(p): str(p) for p in Path('notices').iterdir()})
with zipfile.ZipFile('dist/Scanline-2.4.5-SD.zip') as z:
    assert sorted(z.namelist()) == sorted([app + k for k in files] + [f"codes/{t}.gct" for t in targets] + list(defaults()) + [d+"/" for d in folders()])
    for name, data in defaults().items():
        assert z.read(name) == data
        # Strict 240p + deflicker-off preservation across EVERY RetroArch profile!
        if name.endswith('/retroarch.cfg'):
            txt = data.decode('ascii')
            assert 'video_fullscreen_y = "240"' in txt, f'240p missing in {name}'
            assert 'video_smooth = "false"' in txt, f'video_smooth off missing in {name}'
            assert 'video_vfilter = "false"' in txt, f'deflicker-off missing in {name}'
        # Exact 1:1 224-in-240 CRT centering on both Horizontal & TATE arcade profiles!
        if name in ('apps/retroarch-arcade/retroarch.cfg', 'apps/retroarch-arcade-tate/retroarch.cfg'):
            txt = data.decode('ascii')
            assert 'aspect_ratio_index = "23"' in txt, f'custom aspect missing in {name}'
            assert 'custom_viewport_width = "640"' in txt, f'viewport width missing in {name}'
            assert 'custom_viewport_height = "224"' in txt, f'224p height missing in {name}'
            assert 'custom_viewport_x = "0"' in txt, f'viewport x missing in {name}'
            assert 'custom_viewport_y = "8"' in txt, f'8px top/bottom centering missing in {name}'
    # Bundled menu BGM must match source/bgm.c parse_wave() (32 kHz 16-bit stereo PCM).
    bgm = z.read('menu240/bgm.wav')
    assert bgm[:4] == b'RIFF' and bgm[8:12] == b'WAVE'
    end = struct.unpack_from('<I', bgm, 4)[0] + 8
    assert 12 <= end <= len(bgm)
    pos, pcm, data_ok = 12, False, False
    while pos <= end - 8:
        cid, csz = struct.unpack_from('<4sI', bgm, pos)
        pos += 8
        assert csz <= end - pos
        if cid == b'fmt ':
            assert csz >= 16
            pcm = struct.unpack_from('<IIII', bgm, pos) == (0x00020001, 32000, 128000, 0x00100004)
        elif cid == b'data':
            assert pcm and csz >= 4 and csz % 4 == 0
            data_ok = True
            break
        assert not ((csz & 1) and csz == end - pos)
        pos += csz + (csz & 1)
    assert data_ok, 'menu240/bgm.wav failed parse_wave() header validation'
    for name, path in files.items():
        assert z.read(app + name) == Path(path).read_bytes(), name
    meta = ET.fromstring(z.read(app + 'meta.xml'))
    assert meta.findtext('name') == 'Scanline' and meta.findtext('version') == '2.4.5'
    icon = z.read(app + 'icon.png')
    assert icon.startswith(b'\x89PNG\r\n\x1a\n')
    assert struct.unpack('>II', icon[16:24]) == (128, 48)
    dol = z.read(app + 'factory.dol')
    for t in targets:
        data = video(t)
        assert z.read(f"codes/{t}.gct") == data and dol.count(data) == 1
    sig = z.read(app + 'factory.sig')
    assert len(sig) == 160
    assert sig[:48] == struct.pack('>8sII32s', b'SCAN240A', 20405, len(dol),
                                   hashlib.sha256(dol).digest())
    key = serialization.load_pem_public_key(Path('release.pub').read_bytes())
    signature = utils.encode_dss_signature(int.from_bytes(sig[96:128], 'big'),
                                           int.from_bytes(sig[128:], 'big'))
    key.verify(signature, sig[:96], ec.ECDSA(hashes.SHA256()))
print('SD layout, strict 240p/deflicker-off configs, metadata, packaged files and signed factory image passed')

# Exercise the layout a user actually extracts, including exact root paths.
from tempfile import TemporaryDirectory
with TemporaryDirectory() as tmp:
    with zipfile.ZipFile('dist/Scanline-2.4.5-SD.zip') as z:
        z.extractall(tmp)
    root = Path(tmp)
    for t in targets:
        assert (root/'codes'/f'{t}.gct').read_bytes() == video(t)
    assert (root/app/'factory.dol').read_bytes() == dol
    gecko_sha = '538a5bb5a09d250527a1cfa032c59568f6558448e2f523d793be53504e060210'
    assert hashlib.sha256((root/app/'gecko-boot.dol').read_bytes()).hexdigest() == gecko_sha
    assert bytes.fromhex(gecko_sha) in dol
with zipfile.ZipFile('dist/Scanline-2.4.5-source.zip') as z:
    names = Path('scripts/inputs.txt').read_text().splitlines()
    assert z.namelist() == ['scanline/'+n for n in names]
    for n in names:
        assert z.read('scanline/'+n) == Path(n).read_bytes()
print('Fresh extraction, helper pin and source parity passed')

import subprocess
from check_bios import detected, locations

with TemporaryDirectory() as work:
    base = Path(work)
    root = base/'sd:'
    with zipfile.ZipFile('dist/Scanline-2.4.5-SD.zip') as archive:
        archive.extractall(root)
        dirs = {i.filename[:-1] for i in archive.infolist() if i.is_dir()}
        assert all(str(parent) in dirs for name in archive.namelist()
                   for parent in Path(name).parents if str(parent) != ".")
        assert all((root/d).is_dir() and ('sd:/'+d+'\0').encode() in dol for d in dirs)
        overlays = {
            'menu240/gamegear/overlays/gamegear-1702.png',
            'menu240/ngp/overlays/ngp-1702.png',
            'menu240/lynx/overlays/super-lynx.png',
            'menu240/wsc/overlays/wsc-1702.png',
        }
        assert {p for p in defaults() if Path(p).suffix not in
                {'.cfg','.m3u','.txt','.opt','.rmp','.wav'}} == overlays
    exe = base/'layout'
    subprocess.run(['cc','-Wall','-Werror','tests/layout.c','source/launch.c','-o',exe], check=True)
    def run(*args):
        return subprocess.check_output([exe,*args],cwd=base,text=True).splitlines()
    def put(path, data='fixture'):
        (root/path).write_text(data)
    def snapshot():
        return {p:p.read_bytes() for p in root.rglob('*') if p.is_file()}
    assert not run() and not detected(root)
    for path in locations():
        put(path)
    assert detected(root) == set(locations())
    for path in dirs:
        if path.endswith('/.extras'):
            put(path+'/hidden.zip')
    put('roms/lynx/empty.lnx','')
    put('roms/arcade/TATE/cps2/qsound.zip')
    assert not run()
    expected = set()
    for prefix in ('','TATE/'):
        profile = 'apps/retroarch-arcade'+('-tate' if prefix else '')
        cfg = (root/profile/'retroarch.cfg').read_text()
        assert ('video_rotation = "1"' in cfg) == bool(prefix)
        assert 'system_directory = "sd:/menu240/arcade/system"' in cfg
        for family in ('classic','cps1','cps2','mame','neogeo'):
            if prefix and family=='neogeo': continue
            path = 'roms/arcade/'+prefix+family+'/game_'+family+'.zip'
            put(path)
            core = {'classic':'fbalpha2012','mame':'mame2003_plus'}.get(family,'fbalpha2012_'+family)
            expected.add(f'sd:/{path}\tsd:/{profile}/{core}_libretro_wii.dol\tgame_{family}')
    assert set(run()) == expected and len(run())==9
    put('menu240/arcade-titles.tsv','game_classic.zip\tWide\n')
    put('menu240/arcade-tate-titles.tsv','game_cps2.zip\tTall\n')
    assert sorted(line.split('\t')[-1] for line in run())==['Tall','Wide']
    put('apps/retroarch-arcade-tate/retroarch.cfg','custom rotation')
    put('menu240/arcade/saves/game.sav')
    put('roms/pcfps/prboom/Nerve.m3u','user playlist')
    (root/'roms/arcade/TATE/mame/game_mame.zip').rename(root/'held.zip')
    (root/'roms/sgx/.extras/hidden.zip').unlink()
    (root/'wiisxrx/bios').rename(root/'held-bios')
    before = snapshot()
    for d in ('roms/arcade/TATE/mame','roms/pcfps/sw/music','roms/sgx/.extras','roms/lynx/.extras/raw',
              'fceugx/roms/NES/Europe','patches/nes'):
        (root/d).rmdir()
    run('setup')
    run('setup')
    assert before == snapshot() and all((root/d).is_dir() for d in dirs)
    for name,suffix,sub in [('NES','NES Rom Pack','Europe'),('FDS','Family Disk System Rom Set',None)]:
        old = root/'fceugx/roms'/name
        legacy = old.with_name('Legacy '+suffix)
        old.rename(legacy)
        if sub:
            (legacy/sub).rmdir()
        run('setup')
        assert not old.exists() and not (legacy/'Translations').exists()
        if sub:
            assert (legacy/sub).is_dir()
        else:
            assert (root/'menu240/exact/fceugx/roms'/legacy.name).is_dir()
    print(len(dirs),'explicit directories, BIOS placement, clean menus, 9 arcade routes and upgrade passed')

assert Path('source/engine_list.inc').read_text() == generate()
assert Path('notices/Engines').read_text().splitlines()[-31:] == [
    f'{name} {size} {PORTS[path]} {path}' for path, name, size in rows]
assert all((f'sd:/{p}\0').encode() in dol and PORTS[p].encode() in dol for p,_,_ in rows)
assert len({PORTS[p] for p,_,_ in rows}) == 25
assert b'engines.txt' not in dol and b'scanline-v1.idx' not in dol
assert b'https://github.com/%s/releases/download/v2.4.5/%s' in dol
assert b'https://buildbot.libretro.com/nightly/nintendo/wii/latest/%s.zip' in dol
assert all((core + '\0').encode() in dol for core in BUILDBOT_CORES)
assert b'https://ff3mmo.com/scanline' in dol
with zipfile.ZipFile('dist/Scanline-2.4.5-SD.zip') as archive:
    assert set(archive.namelist()) & set(PORTS) == {'apps/menu240/gecko-boot.dol'}
    assert not any(n.lower().endswith(('.pk3','.wad','.grp','.iso','.rom','.bios')) for n in archive.namelist())
print('All 31 signed path and digest pins, 25 identities, bundled clean-room gecko-boot.dol, GitHub + Libretro buildbot URLs and SD exclusions passed')
