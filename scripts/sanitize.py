"""Remove compiler workstation paths from newlib diagnostics, preserving DOL offsets."""
import re
from pathlib import Path
for name in ('boot.dol','scanline.dol'):
    path=Path(name)
    data=path.read_bytes()
    path.write_bytes(re.sub(rb'/home/[^\x00\n]+/newlib/libc/',lambda m:b'newlib/libc/'.rjust(len(m[0]),b' '),data))
