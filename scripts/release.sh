#!/usr/bin/env bash
# Local only. Run from a fresh checkout, with the key outside the tree.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${1:?Pass the external signing key path}"
export PYTHONOPTIMIZE=0
test ! -e dist/scanline.sig || { echo "Use a fresh checkout to preserve signed assets" >&2; exit 1; }
bash build.sh
bash tests/run.sh
python3 scripts/sign.py "$1"
python3 scripts/package.py
(cd dist && sha256sum -c SHA256SUMS)
