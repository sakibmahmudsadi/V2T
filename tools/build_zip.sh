#!/usr/bin/env bash
# Builds the ready-to-run download: dist/V2T-windows-x64.zip
# It holds the programs, the speech engine and the model, so nobody needs Handy
# or any setup. Your own config.json and logs are never put in it.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$HERE"
export PATH="/c/mingw64/bin:$PATH"

MODEL="${MODEL:-$(python tools/project.py)}"
[ -f "$MODEL" ] || { echo "error: no model file ('$MODEL'); set MODEL=" >&2; exit 1; }

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build build > /dev/null

STAGE="$HERE/dist/download"
APP="$STAGE/V2T"
ZIP="$HERE/dist/V2T-windows-x64.zip"
rm -rf "$STAGE" "$ZIP" "$ZIP.sha256"
mkdir -p "$APP/engine" "$APP/model"

cp build/V2T.exe build/V2TWorker.exe LICENSE "$APP/"
cp engine/*.dll "$APP/engine/"
# The GPU backend is off by default, large, and needs a Vulkan driver.
rm -f "$APP/engine/ggml-vulkan.dll"
cp -L "$MODEL" "$APP/model/"
# An empty model_path means "the .gguf in the model folder next to V2T.exe".
sed 's|"model_path": *"[^"]*"|"model_path": ""|' config.example.json > "$APP/config.json"
cp docs/THIRD_PARTY.txt install/uninstall.ps1 "$APP/"
cp -r docs/licenses "$APP/"

(cd "$STAGE" && /c/Windows/System32/tar.exe -a -c -f "$(cygpath -w "$ZIP")" V2T)
rm -rf "$STAGE"
# install.ps1 checks the download against this.
sha256sum "$ZIP" | cut -d" " -f1 > "$ZIP.sha256"
echo "download -> $ZIP ($(du -m "$ZIP" | cut -f1) MB)"
