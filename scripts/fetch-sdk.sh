#!/bin/sh
# Pin the VIBE FM SDK to the revision mda-vibe was built and validated against.
set -e
cd "$(dirname "$0")/.."
SDK_DIR="sdk"
SDK_URL="https://github.com/Vibe-FM-SDK/vibe-fm-sdk.git"
SDK_COMMIT="2ac234088ee5e2da4503f380f3a167d253cc75d4"

if [ -d "$SDK_DIR/.git" ]; then
  git -C "$SDK_DIR" fetch --quiet origin "$SDK_COMMIT"
  git -C "$SDK_DIR" checkout --quiet "$SDK_COMMIT"
else
  echo "The SDK is vendored. To refresh it from upstream, remove $SDK_DIR and run:"
  echo "  git clone $SDK_URL $SDK_DIR && git -C $SDK_DIR checkout $SDK_COMMIT"
fi
echo "SDK pinned at $SDK_COMMIT"
