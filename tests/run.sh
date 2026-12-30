#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
root=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/sd:/apps/menu240"
cp defaults/catalog.tsv "$tmp"
for test in engine_ui clock press menu_nav usbpad/letters usbpad/test sfx pin video fps; do
 extra=()
 case "$test" in
 video|fps) extra=(source/launch.c);;
 sfx) extra=(source/sfx.c -lm);;
 pin) extra=(source/pin.c source/wiilink.c);;
 esac
 cc -O2 -Wall -Werror -Itests/usbpad/fake tests/$test.c "${extra[@]}" -o "$tmp/test"
 (cd "$tmp"; ./test)
done
cc -O2 -Wall -Werror tests/art_retry.c source/{art,thumbs,launch}.c -Wl,--wrap=statvfs -lpng -o "$tmp/art_retry"
(cd "$tmp"; ./art_retry)
make -C deps/bearssl-0.6 -j2 lib >/dev/null
python3 tests/report.py
python3 tests/engines.py
cp source/update.[ch] "$tmp"
sed -n '/^static void check_updates(void)/,/^}/p' source/main.c > "$tmp/dialog.inc"
cp scripts/{sign,trust}.py "$tmp"
cd "$tmp"
mkdir source
python - <<'PY'
from sign import *
key=ec.generate_private_key(ec.SECP256R1())
Path('release.pub').write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,serialization.PublicFormat.SubjectPublicKeyInfo))
import trust
for p,v in [('sd:/apps/menu240/factory',20305),('new',20306)]:
 b=Path('real.dol').read_bytes() if Path('real.dol').exists() else bytes([v%256])*500000
 Path(p+'.dol').write_bytes(b)
 Path(p+'.sig').write_bytes(manifest(key,b,v,'Update verification'))
PY
for test in approval update; do
  cc -O2 -Wall -Werror -I. -Isource -I"$root/deps/bearssl-0.6/inc" "$root/tests/$test.c" update.c "$root/deps/bearssl-0.6/build/libbearssl.a" -o test
  ./test
done
