# AGENTS.md — working agreement for V2T

V2T is an **offline voice-typing tool for Windows**. It transcribes speech with the
user's existing local model — NVIDIA Parakeet Unified EN 0.6B (GGUF) — and types the result into
whatever window has focus. It is deliberately tiny, always-listening for one hotkey, and it
**never touches the network**.

Spec: `docs/superpowers/specs/2026-11-14-v2t-offline-dictation-design.md`
Plan: `docs/superpowers/plans/2026-11-14-milestone1-engine-binding.md`

---

## 1. Non-negotiable rules

1. **Never add network capability.** No sockets, no HTTP client, no updater, no telemetry, no
   "check for a newer model". The finished binaries must import no networking DLL — this is
   verified after each build (Task 6 of the plan) and is the product's core promise.
2. **Never re-implement inference.** The engine is `transcribe.dll` (transcribe-cpp v0.4.0),
   already on disk. Do not vendor, port, or "improve" the model code. Bind it and call it.
3. **Never change the model.** The user's GGUF (`parakeet-unified-en-0.6b-Q8_0.gguf`) is the
   model they chose and trust. Do not substitute, re-quantise, or download another one.
4. **Keep the controller small.** The always-on process must stay at a few MB. Anything that
   needs the model, or that allocates megabytes, belongs in the worker process.
5. **One visible thing.** The app shows nothing until the hotkey is pressed; then one mic button
   docks to the right edge of the screen. The tray icon is the one permanent presence (it only
   redraws while it animates). No overlay panel, no dialogs.
6. **Windows first, portable by construction.** Optimize for Windows, but keep platform calls
   behind the `src/platform/<os>/` interfaces so a Linux port is new backends, not a rewrite.

## 2. Layout

```
src/core/          portable logic — no OS headers, no platform assumptions
  wav.*            WAV file → mono float32 @ 16 kHz
  text.*           filler-word removal, whitespace tidy, trailing space
  log.*            leveled logger
  tray_art.*       the tray icon artwork (signed-distance shapes, no image files)
src/engine/        the transcribe.dll C ABI (the only place that knows about the engine)
  transcribe_api.*
src/platform/win32/ Win32 backends (hotkey, audio, typing, mic button) — Milestone 2+
src/worker/        model host process (CLI in Milestone 1)
src/controller/    always-on process — Milestone 2+
engine/            runtime DLLs copied from the Handy install (git-ignored)
tools/             helper scripts (engine setup, corpus regression)
docs/              spec + plan
```

**Portability rule:** `src/core/` must compile with no `<windows.h>` anywhere. `src/worker/` is
already portable (it only calls the engine). Only `src/platform/win32/` may include Windows
headers.

## 3. The engine contract

- Engine DLL: `engine/transcribe.dll` (**transcribe-cpp v0.4.0**), plus `ggml*.dll`,
  `msvcp140*.dll`, `vcruntime140*.dll` in the same folder. `onnxruntime.dll` is deliberately
  absent — the Silero VAD runs on ggml.
- Bind via `LoadLibrary` + `GetProcAddress`. **No import lib, no link-time dependency.**
- **Validate at startup:** `transcribe_version()` must equal `"0.4.0"`, and
  `transcribe_abi_struct_size(TRANSCRIBE_ABI_MODEL_LOAD_PARAMS)` / `...(SESSION_PARAMS)` must equal
  `sizeof()` of our mirrored structs (24 and 24). Fail loudly and early — never continue against
  a mismatched ABI.
- **The shipped DLL is not byte-identical to the published crates.io release.** It reports 32 bytes
  for `transcribe_stream_text` where the published header describes 64, and 16 bytes for
  `transcribe_backend_init_params` where the header describes 24. Trust the DLL's own
  `transcribe_abi_struct_size()` over the published header, and keep the `struct_size` prefix
  protocol so a shorter library struct can only ever write a prefix of ours.
- **Backends must be initialised explicitly.** The engine does *not* register compute backends on
  its own: call `transcribe_init_backends_default()` once, before the first model load. Without it
  the model load fails with "failed to initialize CPU backend".
- **Backend mask.** `TRANSCRIBE_BACKENDS=cpu` (or `cpu,vulkan`, ...) narrows which backends the
  engine may register — it keeps the GPU driver out of the process, which is worth doing because
  registering a GPU backend runs driver code and a broken driver can take the process down before
  any model loads. The engine reads it through its own CRT instance, so it must be set **before the
  process starts**: the controller sets it in the worker's environment when spawning the worker.
  Setting it from inside the process is too late (the CRT caches the environment at DLL load).
- **ggml finds its backends by scanning a directory** for `ggml-<name>-*.dll`. The directories it
  scans are the executable's folder and the current directory. `transcribe_init_backends_default()`
  handles this package-locally (it uses the folder of `transcribe.dll`), so the engine payload can
  live in its own `engine/` folder.
- The model is loaded with `mmap`; its ~731 MB of weights are file-backed. RSS shows them, but the
  pages are shared and reclaimable.
- PCM contract: **mono float32 @ 16 000 Hz**. The library does not resample — we do.
- **Decode path matters.** For this model the *live streaming* decode and the one-shot batch decode
  produce different text (the batch decode truncates and drops punctuation). Handy uses streaming,
  so we do too: `transcribe_stream_begin` → `transcribe_stream_feed` in **512-sample (32 ms)
  frames** (the default; `--frame` changes it) → `transcribe_stream_finalize` →
  `transcribe_stream_get_text`. The one-shot batch run
  stays as the fallback for when a stream yields nothing.

## 4. Build, test, run

```bash
# one-time: pull the engine DLLs out of the Handy install
bash tools/setup_engine.sh

# configure + build (MinGW-w64 g++ is at C:/mingw64/bin)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

# self-test (wav + text + ABI checks)
build/V2TWorker.exe --selftest

# transcribe a file offline
build/V2TWorker.exe \
  --model "C:/Users/SADI/.cache/huggingface/hub/models--handy-computer--parakeet-unified-en-0.6b-gguf/snapshots/7e948f21b7bdbac698d3318db9d350f1096f3b6c/parakeet-unified-en-0.6b-Q8_0.gguf" \
  --file "C:/Users/SADI/AppData/Roaming/com.pais.handy/recordings/handy-1794595283.wav"

# golden-corpus regression against Handy's own transcripts
python tools/snapshot_corpus.py   # once: copy Handy's recordings + transcripts into corpus/
python tools/corpus_check.py

# edge cases: malformed input must fail cleanly, never crash
python tools/edge_cases.py

# offline proof + memory probe
python tools/audit.py --model <gguf> --file <wav>
```

`tools/corpus_check.py` compares our output with the transcripts Handy stored for the same
recordings. It reads `corpus/` (git-ignored: WAVs + `transcripts.json`), a snapshot taken by
`tools/snapshot_corpus.py`, because Handy prunes its own recordings folder while it runs —
never point a test at `%APPDATA%/com.pais.handy/recordings` directly. It must stay at **≤ 5 % corpus
word error rate**; a regression above that is a bug, not a rounding difference. It currently reads
**0.00 %** — every recording matches Handy's transcript word for word.

## 5. Code conventions

- C++17, no third-party libraries, no exceptions across the FFI boundary, no RTTI dependency.
- Every file has one job. If a file grows past ~400 lines, split it.
- Errors are reported as `bool ok` + `std::string& err` (never exceptions) in the core and the
  engine binding.
- Comments explain **why**, not what. Match the style of the files already in the tree.
- No `Sleep` polling loops where a condition variable or message loop would do — the controller
  must not burn a core while idle.

## 6. Commit convention

```
feat(scope): what changed
fix(scope): what was broken
chore(scope): housekeeping
test(scope): tests only
docs(scope): documentation only
```

Commit after every task in the plan. Never commit `engine/`, `build/`, or `logs/`.

## 7. Current state

All milestones are done and pushed to `github.com/sakibmahmudsadi/V2T` (branch `main`).

- **Milestone 0 (done):** Handy's updater disabled (`HANDY_DISABLE_UPDATER=1`,
  `update_checks_enabled: false`, `Handy Offline.cmd`).
- **Milestone 1 (done):** engine binding + offline CLI transcription + golden corpus + edge cases
  + self-test.
- **Milestones 2–3 (done):** hotkey hook, waveIn capture, SendInput typing; the controller/worker
  split with a 60 s idle unload; the worker is reused between takes (the model loads once).
- **Milestone 4 (done):** live streaming decode (primary path, batch fallback), the mic button,
  the tray icon (Handy-style monochrome glyphs from `src/core/tray_art.*`, theme-aware, animated
  while recording and decoding).
- **Shell integration (2026-11-27):** no console window (GUI subsystem), one copy per session,
  autostart via HKCU `Run` and the tray icon promoted onto the taskbar once — both only for release
  builds (`src/platform/win32/autostart.*`, `TrayIcon::promote_step`). Tests refuse to run while
  the user's V2T is running.
- **Config file (`config.json`), README, BUILD.md (the rebuild guide).**
- **Hotkey dialog + memory trim (2026-12-04):** tray menu *Change hotkey…* opens
  `src/platform/win32/hotkey_dialog.*`; while it is open the LL hook is in capture mode
  (`HotkeyListener::begin_capture`) and swallows every key. Saving calls `set_combo` and
  `set_config_hotkey` (rewrites only the `"hotkey"` array). After startup and after every take the
  controller frees the audio buffer's capacity and calls `SetProcessWorkingSetSize(-1, -1)`:
  idle private working set ~0.4 MB.
- **Settings window (2026-12-18):** the tray menu is Type again, Settings… and Quit. Settings
  (`settings_dialog.*`) holds the hotkey, "?" on bare questions, the full stop switch and Word fixes
  (`words_dialog.*`); Type again is in the tray menu. See `CLAUDE.md`.
- **Latest work:** see `CLAUDE.md`.

## 7a. Bugs that were real — do not reintroduce

1. **waveIn deadlock.** `waveInReset` ran while the waveIn callback was inside
   `waveInAddBuffer`. Fixed with the `stopping_` / `in_add_buffer_` guards in
   `src/platform/win32/audio.cpp`. Do not simplify them away.
2. **Pipe-write deadlock.** The shared controller/worker mutex was held across a blocking pipe
   write. Never hold it across a write that can block.
3. **Double audio send.** Audio crossed the pipe twice (stream and batch both sent it). Fixed:
   the worker accumulates stream audio and `batch` decodes its own copy — audio crosses the pipe
   exactly once.
4. **Idle unload mid-take.** The 60 s idle timer killed the worker while a take was running. The
   timer now only fires when no take is active.
5. **Frame-size red herring.** A sweep over 160–960 samples produced identical WER. The residual
   ~1.56 % corpus WER vs Handy is because Handy feeds only VAD-filtered speech frames. Do not
   "fix" accuracy by tuning `--frame`.
6. **Test design.** Controller tests check mic-button *visibility* (`IsWindowVisible` — hidden
   windows are created once and reused) and wait on log content, not fixed sleeps.
7. **Tests that named a file in Handy's folder.** Handy prunes
   `%APPDATA%/com.pais.handy/recordings` while it runs; `handy-1794634700.wav` vanished and
   broke two suites. Tests read the `corpus/` snapshot (`tools/snapshot_corpus.py`) instead.
8. **Repeated last words (stale waveIn buffers).** The capture callback delivered
   `dwBufferLength` instead of `dwBytesRecorded`. On stop, `waveInReset` hands back the
   half-filled buffer and every queued one; their unrecorded part still held audio from the
   previous turn round the 4 × 250 ms ring, so the last ~1 s of speech reached the model twice
   and the final 2–4 words were typed twice. Always deliver `dwBytesRecorded`.
   `V2T.exe --capture-check` (run by `controller_test.py`) fails if a buffer is delivered twice
   or more audio arrives than was recorded.
9. **Hotkey needed two presses (hook on a busy thread).** The keyboard hook shared the UI thread,
   which blocks 0.2–0.5 s in `waveInOpen`; key events waited on it, a release could be dropped,
   and the next press was ignored. The hook lives on its own thread and must stay there: never
   do work in the hook or its callbacks (they only post messages), and decide the combo from
   `GetAsyncKeyState`, not from remembered key state. `tools/hotkey_stress.py` checks both.

## 8. Before calling any work done

Show the command output that proves it: build output, `--selftest` output, corpus-check table, and
the import audit for the binaries. A claim without output is not evidence.
