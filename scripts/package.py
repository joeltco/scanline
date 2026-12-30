"""From the project root after build.sh and sign.py."""
from pathlib import Path
from hashlib import sha256
import re, subprocess, sys, tarfile, zipfile
from video import targets, video
from defaults import files as defaults, folders

def check(name, data):
    if re.search(rb'/home/[^/]+/projects|BEGIN (?:EC |RSA |OPENSSH )?PRIVATE KEY|github[_]pat_|ghp_[A-Za-z0-9]{30}|192\.168\.\d+\.\d+', data, re.I):
        raise ValueError(name)

if not __debug__:
    sys.exit("Packaging requires verification enabled")
source = {}
for name in Path('scripts/inputs.txt').read_text().splitlines():
    if not name or name.startswith("/") or ".." in Path(name).parts or "scanline/"+name in source:
        raise ValueError(name)
    path = Path(name)
    assert path.is_file() and not path.is_symlink() and path.resolve().is_relative_to(Path.cwd())
    assert path.suffix.lower() not in ('.dol','.elf','.wad','.app','.key','.pem','.bin','.raw','.gct')
    if path.suffix == '.tgz':
        with tarfile.open(path) as archive:
            for item in archive:
                if item.isfile():
                    check(item.name, archive.extractfile(item).read())
    source['scanline/'+name] = path.read_bytes()
sd = {'apps/menu240/'+n: data for k,data in source.items()
      if (n:=k.removeprefix('scanline/')) in ('scripts/engines.py','scripts/import_ports.py','scripts/check_bios.py','LICENSE','icon.png','meta.xml','QUICKSTART.txt')
      or n.startswith('notices/')}
for src,dest in [('boot.dol','boot.dol'),('dist/scanline.dol','factory.dol'),('dist/scanline.sig','factory.sig'),('dist/gecko-boot.dol','gecko-boot.dol')]:
    data = Path(src).read_bytes()
    if dest == 'gecko-boot.dol':
        assert sha256(data).hexdigest() == '538a5bb5a09d250527a1cfa032c59568f6558448e2f523d793be53504e060210'
    sd['apps/menu240/'+dest] = data
for title in targets:
    sd[f'codes/{title}.gct'] = video(title)
sd.update(defaults())
sd.update({d+"/":b"" for d in folders()})
artifacts = [Path('dist/scanline.dol'),Path('dist/scanline.sig')]
for kind, files in [('source',source), ('SD',sd)]:
    path = Path(f'dist/Scanline-2.3.10-{kind}.zip')
    with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in files.items():
            check(name,data)
            entry = zipfile.ZipInfo(name)
            entry.external_attr = (0o40755 << 16 | 16) if name.endswith('/') else ((0o100755 if name.endswith('.sh') else 0o100644) << 16)
            z.writestr(entry,data,compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(path) as z:
        assert z.testzip() is None and z.namelist()==list(files)
        assert all(z.read(name)==data for name,data in files.items())
    artifacts.append(path)
subprocess.run([sys.executable,'tests/release.py'],check=True)
Path('dist/SHA256SUMS').write_text(''.join(sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n' for p in artifacts))
