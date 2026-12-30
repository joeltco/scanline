"""Build a local membership filter from public libretro-thumbnails Git tree
paths (JSON [revision, paths], as cached by the host packer). No user data."""
import json, sys
from pathlib import Path

systems = "nes snes gb genesis psx mame gamegear ngp pce sgx sms a2600 a7800 lynx wsc msx msx2 a5200 - fds gbc gba segacd ngpc".split()
index = {}
print("/* Exact name fingerprints, low bits are title and snap availability. */")
print("static const uint64_t catalog[] = {")
for core, key in enumerate(systems):
    if key == '-':
        continue
    revision, names = json.loads((Path(sys.argv[1]) / (key+'.json')).read_text())
    print(f"/* {key} {revision} */")
    for path in names:
        kind, _, name = path.partition('/')
        if not name.endswith('.png') or kind not in ('Named_Titles', 'Named_Snaps'):
            continue
        stem = name[:-4]
        if key == 'mame' and json.dumps(stem) not in Path('source/arcade_art.h').read_text():
            continue
        h = 14695981039346656037 ^ core
        for c in stem.encode():
            h = ((h ^ c) * 1099511628211) % (1<<64)
        h &= ~3
        old, mask = index.get(h,(stem,0))
        assert old == stem
        index[h] = stem, mask | (1 if kind == 'Named_Titles' else 2)
for h, (_, mask) in sorted(index.items()):
    print(f"0x{h|mask:016x}ULL,")
print("};")
