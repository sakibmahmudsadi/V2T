#!/usr/bin/env bash
# Runs the whole test suite. Every step prints what it checked.
set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$HERE"

export PATH="/c/mingw64/bin:$PATH"

# The speech model: model_path in config.json, or V2T_MODEL.
MODEL="$(python tools/project.py)" || exit 1

# The single-file tests use one recording from corpus/, the stable snapshot of
# Handy's recordings (Handy prunes its own folder; tools/snapshot_corpus.py).
REFERENCE_WAV="$(python -c 'import sys; sys.path.insert(0, "tools"); from snapshot_corpus import reference_recording; print(reference_recording())')" \
  || { echo "no corpus: run python tools/snapshot_corpus.py"; exit 1; }

failures=0
step() {
  local name="$1"; shift
  echo
  echo "=============================================================="
  echo "  $name"
  echo "=============================================================="
  if "$@"; then
    echo "--> PASS: $name"
  else
    echo "--> FAIL: $name"
    failures=$((failures + 1))
  fi
}

echo "building..."
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null 2>&1
cmake --build build > /dev/null 2>&1 || { echo "build failed"; exit 1; }
echo "build ok"

step "engine self-test" ./build/V2TWorker.exe --selftest
step "golden corpus (vs Handy's transcripts)" python tests/corpus_check.py
step "edge cases" python tests/edge_cases.py
step "controller <-> worker protocol" python tests/ipc_test.py
step "streaming does not hang on silence" python tests/silence_test.py
step "controller hotkey" python tests/controller_test.py
step "every hotkey press counts" python tests/hotkey_stress.py --cycles 8
step "tray menu settings" python tests/tray_menu_test.py
step "the model is released when idle" python tests/idle_unload_test.py --idle-seconds 5
step "the mic button renders" python tests/icon_test.py
step "offline audit (no networking DLL)" python tests/audit.py --model "$MODEL" \
  --file "$REFERENCE_WAV"

echo
echo "=============================================================="
if [ "$failures" -eq 0 ]; then
  echo "  ALL TESTS PASSED"
  echo "=============================================================="
  exit 0
fi
echo "  $failures TEST(S) FAILED"
echo "=============================================================="
exit 1
