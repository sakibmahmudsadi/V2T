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
rm -rf "$DIST"
mkdir -p "$DIST/engine"

cp build/V2T.exe "$DIST/"
cp build/V2TWorker.exe "$DIST/"
cp engine/*.dll "$DIST/engine/"
cp config.json "$DIST/"
cp config.example.json "$DIST/"
cp README.md "$DIST/"

echo "release -> $DIST"
ls -la "$DIST"
du -sh "$DIST"
