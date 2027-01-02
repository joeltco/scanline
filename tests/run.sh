#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
root=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/sd:/apps/menu240"
cp defaults/catalog.tsv "$tmp"
for test in engine_ui clock press menu_nav usbpad/letters usbpad/test sfx pin wiilink video fps; do
 extra=()
 case "$test" in
 video|fps) extra=(source/launch.c);;
 sfx) extra=(source/sfx.c -lm);;
 pin) extra=(source/pin.c source/wiilink.c);;
 wiilink) extra=(source/wiilink.c);;
 usbpad/test) extra=(source/usbkey.c);;
 esac
 cc -O2 -Wall -Werror -Itests/usbpad/fake tests/$test.c "${extra[@]}" -o "$tmp/test"
 (cd "$tmp"; ./test)
done
cc -O2 -Wall -Werror tests/art_retry.c source/{art,thumbs,launch}.c -Wl,--wrap=statvfs -lpng -o "$tmp/art_retry"
(cd "$tmp"; ./art_retry)
make -C deps/bearssl-0.6 -j2 lib >/dev/null
python3 tests/engines.py
cp source/update.[ch] "$tmp"
cp scripts/{sign,trust}.py "$tmp"
cd "$tmp"
mkdir source
python - <<'PY'
from sign import *
key=ec.generate_private_key(ec.SECP256R1())
Path('release.pub').write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,serialization.PublicFormat.SubjectPublicKeyInfo))
import trust
for p,v in [('sd:/apps/menu240/factory',20500),('same',20500),('old',20407),('new',20501)]:
 b=Path('real.dol').read_bytes() if Path('real.dol').exists() else bytes([v%256])*500000
 Path(p+'.dol').write_bytes(b)
 Path(p+'.sig').write_bytes(manifest(key,b,v,'Update verification'))
PY
cc -O2 -Wall -Werror -I. -Isource -I"$root/deps/bearssl-0.6/inc" "$root/tests/update.c" update.c "$root/deps/bearssl-0.6/build/libbearssl.a" -o test
./test
cc -O2 -Wall -Werror -DONLINE_CLIENT_STANDALONE -I"$root/tests/net" -I"$root/source" -I"$root/deps/bearssl-0.6/inc" \
  "$root/tests/online_unit.c" "$root/source/ed25519.c" "$root/source/online_store.c" \
  "$root/source/online_patch.c" "$root/source/online_client.c" "$root/source/online_ui.c" \
  "$root/source/usbkey.c" "$root/source/launch.c" \
  "$root/deps/bearssl-0.6/build/libbearssl.a" -lz -o "$tmp/online_unit"
(cd "$tmp"; ./online_unit)
python3 "$root/tests/online_loopback.py"
