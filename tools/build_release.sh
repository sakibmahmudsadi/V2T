#!/usr/bin/env bash
# Builds a portable release folder: dist/V2T/
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$HERE"
export PATH="/c/mingw64/bin:$PATH"

# A running V2T holds dist/V2T/V2T.exe open: the rm -rf below would then
# delete everything around it and leave a broken folder that the autostart
# entry still points at.
if tasklist //FI "IMAGENAME eq V2T.exe" //NH 2>/dev/null | grep -qi "V2T.exe"; then
  echo "error: V2T is running — quit it (tray icon > Quit V2T) and run this again" >&2
  exit 1
fi

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build build > /dev/null

DIST="$HERE/dist/V2T"
# The user's settings (hotkey, word fixes, tray switches) and the log live in
# the release folder; a rebuild must not wipe them.
KEEP="$(mktemp -d)"
[ -f "$DIST/config.json" ] && cp "$DIST/config.json" "$KEEP/"
[ -d "$DIST/logs" ] && cp -r "$DIST/logs" "$KEEP/"
rm -rf "$DIST"
mkdir -p "$DIST/engine"

cp build/V2T.exe "$DIST/"
cp build/V2TWorker.exe "$DIST/"
cp engine/*.dll "$DIST/engine/"
if [ -f "$KEEP/config.json" ]; then
  cp "$KEEP/config.json" "$DIST/"
  echo "kept your config.json"
elif [ -f config.json ]; then
  cp config.json "$DIST/"
else
  cp config.example.json "$DIST/config.json"
  echo "set model_path in $DIST/config.json before starting V2T"
fi
[ -d "$KEEP/logs" ] && cp -r "$KEEP/logs" "$DIST/"
rm -rf "$KEEP"
cp config.example.json "$DIST/"
cp README.md "$DIST/"

echo "release -> $DIST"
ls -la "$DIST"
du -sh "$DIST"
