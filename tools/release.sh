#!/usr/bin/env bash
# Publishes the current firmware as a GitHub Release that the display installs by itself.
#   1. bump FW_VERSION in src/version.h (e.g. "1.0.1")        2. tools/release.sh        (needs: pio, gh logged in with `gh auth login`)
# Optional: REPO=user/repo  NOTES="what changed"  tools/release.sh
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=$(sed -n 's/^#define FW_VERSION[[:space:]]*"\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\)".*/\1/p' src/version.h)
[ -n "$BUILD" ] || { echo "FW_VERSION (X.Y.Z) not found in src/version.h"; exit 1; }
REPO=${REPO:-$(gh repo view --json nameWithOwner -q .nameWithOwner)}
if gh release view "v$BUILD" --repo "$REPO" >/dev/null 2>&1; then echo "Release v$BUILD already exists - bump FW_VERSION in src/version.h"; exit 1; fi
pio run -e release          # no secrets.h compiled in (see [env:release] in platformio.ini)
BIN=.pio/build/release/firmware.bin
# safety net: refuse to publish if the Wi-Fi password from secrets.h ended up inside the binary
if [ -f src/secrets.h ]; then
  WPASS=$(sed -n 's/^#define WIFI_PASS[[:space:]]*"\(.*\)".*/\1/p' src/secrets.h)
  if [ "${#WPASS}" -ge 6 ] && grep -aqF -- "$WPASS" "$BIN"; then echo "ABORT: Wi-Fi password found inside firmware.bin"; exit 1; fi
fi
if command -v sha256sum >/dev/null; then SHA=$(sha256sum "$BIN" | cut -d' ' -f1); else SHA=$(shasum -a 256 "$BIN" | cut -d' ' -f1); fi
mkdir -p dist && cp "$BIN" dist/firmware.bin && echo "$BUILD $SHA" > dist/version.txt
gh release create "v$BUILD" dist/firmware.bin dist/version.txt --repo "$REPO" --title "v$BUILD" --notes "${NOTES:-Version $BUILD}" --latest
echo "Published v$BUILD. The display picks it up within about 6 hours (or use 'Check for updates now' on its settings page)."
