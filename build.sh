#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
sha256sum -c deps/SHA256SUMS
for file in deps/*.tgz; do tar xzf "$file" -C deps; done
python3 scripts/trust.py
python3 scripts/video.py
python3 scripts/defaults.py
python3 scripts/engines.py
mkdir -p data
podman run --rm --userns=keep-id --memory=1600m --network=none ${CRASH_BUILD:+--env=CRASH_BUILD} -v "$PWD":/src -w /src docker.io/devkitpro/devkitppc@sha256:f97cca81c09ce3a24ebb34cc3e0eb515a9d0490ae3c8be6f1d8e7f4960f17170 bash scripts/compile.sh
python3 scripts/sanitize.py
