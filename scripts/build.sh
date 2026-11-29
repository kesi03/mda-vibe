#!/bin/sh
# Build and validate mda-vibe locally, then put the licences and cheat sheet in the zip.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
export PATH="$ROOT/scripts/shims:$PATH"
if [ -z "${HOME:-}" ]; then HOME="${USERPROFILE:-$ROOT}"; export HOME; fi

if [ -f scripts/fetch-sdk.sh ]; then
  sh scripts/fetch-sdk.sh
fi

sh sdk/tools/build.sh ../firmware/mda-vibe
python3 scripts/package.py
node sdk/tools/vibe-check.mjs sdk/build/mda-vibe.wasm \
  --manifest firmware/mda-vibe/firmware.json --seconds 5
