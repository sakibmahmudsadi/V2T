# CLAUDE.md — orientation for Claude Code

V2T is an **offline voice-typing app for Windows**. Right Ctrl + Right Alt starts and stops
dictation; the transcript is typed at the cursor with `SendInput`. It never touches the network.

Read `AGENTS.md` first — it is the working agreement (non-negotiable rules, engine contract,
code conventions) and §7a lists bugs that were real and fixed. Do not reintroduce them.

## Architecture in one paragraph

Two processes. `V2T.exe` (controller) is always-on and never holds the model: it owns the hotkey
hook (`WH_KEYBOARD_LL`, right/left aware), waveIn capture (16 kHz mono, four 250 ms buffers), the
mic button and tray icon, SendInput typing, and the IDLE→RECORDING→DECODING→TYPING state machine.
`V2TWorker.exe` holds the Parakeet model (~1.05 GB, mostly mmap-backed), is reused between takes,
and exits 60 s after the last take. They talk over a named pipe with length-prefixed frames:
kind 1 is JSON control, kind 2 is float32 audio. Audio crosses the pipe exactly once; the worker
keeps its own copy for the batch fallback. Live streaming decode is the primary path; a batch
decode is the fallback when the stream yields nothing.

## Build and verify

- MinGW g++ 14.2 lives at `C:/mingw64/bin` — `export PATH="/c/mingw64/bin:$PATH"` before cmake.
- `engine/` is git-ignored. After a fresh clone, `bash tools/setup_engine.sh` copies
  `transcribe.dll` and its dependencies out of the Handy install (`HANDY_DIR=` overrides the
  path). Nothing runs without it.
- Full verification, the single command: `bash tools/run_tests.sh` — eleven suites, all must pass
  (all eleven passed on 2026-12-18 after the tray-menu settings).
- Release build: `bash tools/build_release.sh` keeps `dist/V2T/config.json` and `dist/V2T/logs/`
  (the user's tray settings and word fixes live there) — a rebuild never resets them.
- Release build: `bash tools/build_release.sh` → `dist/V2T/`.

## Machine-local facts

- Model: `C:/Users/SADI/.cache/huggingface/hub/models--handy-computer--parakeet-unified-en-0.6b-gguf/snapshots/7e948f21b7bdbac698d3318db9d350f1096f3b6c/parakeet-unified-en-0.6b-Q8_0.gguf`.
  It is the default in `config.json` and in the tests.
- Golden corpus: `corpus/` (git-ignored), a snapshot of the user's Handy recordings plus the
  transcripts from `history.db`, in `corpus/transcripts.json`. **Handy prunes its recordings
  directory while running** (it ate `handy-1794634700.wav`), so tests never read it directly.
  `python tools/snapshot_corpus.py` copies new recordings in and never deletes. As of 2026-11-27
  it holds 5 recordings at 0.00 % WER; single-file tests use the longest (`handy-1795628019.wav`, 16 s).
- PowerShell is not on PATH in the bash environment — use
  `/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe` when a script needs it.
- Git push works with the user's existing credentials. Branch is `main`; everything is pushed.

## Repeated last words — fixed 2026-12-04

The user saw the final 2–4 words of a take typed twice ("…at the last log at the last log").
Cause: `AudioCapture::callback` delivered `dwBufferLength` instead of `dwBytesRecorded`, so on stop
the stale contents of the queued 250 ms buffers (the last ~1 s of speech) were fed again. Proven
before the fix with `V2T.exe --capture-check` (2.50 s delivered in 1.9 s, 3 buffers twice) and after
(1.60 s in 1.6 s, none). `controller_test.py` runs the check. `build_release.sh` now refuses to run
while V2T is running — it once half-deleted `dist/V2T` under the running copy.

## Hotkey needed two presses — fixed 2026-12-06

The user sometimes had to press the hotkey twice, to start or to stop a take. Cause: the
`WH_KEYBOARD_LL` hook ran on the UI thread, which blocks in `waveInOpen` for **220–480 ms** on the
user's Realtek array (measured). Every key event on the system waited for V2T meanwhile; past the
system's hook timeout Windows drops the event for the hook, a key *release* was missed, the stored
"combo is down" state went stale, and the next press was taken for auto-repeat. Fix: the hook has
its own thread that only reads keys (`HotkeyListener::thread_main`), and the combo check reads
`GetAsyncKeyState` for the other keys instead of trusting remembered state. `tools/hotkey_stress.py`
installs a second LL hook and measures how long V2T holds key events up: 172 ms before, 0 ms after.

To quit the user's V2T from a script, post `WM_CLOSE` to the `V2TController` window; a plain
`taskkill` can hit the mic button window instead and leave the app running.

## The microphone lesson (2026-11-16)

The user reported "nothing is transcribing". The cause: the Windows input endpoint was **muted**
(device active, volume 70 %, mute = YES), so V2T recorded silence and transcribed nothing,
quietly. Handy was ruled out (it was stopped and silence persisted), privacy settings were ruled
out, and the endpoint was unmuted with `tools/mic_state.py --unmute`.

What the app does since commit `5b6479e`: lists the capture devices in the log at startup, turns
the tray icon's red "!" with "no sound from the microphone" after 4 s of silence, and accepts a
`microphone` substring in `config.json` to pick a device (a disconnected Bluetooth headset is
often also in the list).

Handy was stopped during the diagnosis; it can be relaunched with `Handy Offline.cmd` and both
apps coexist.

When someone says "it's not transcribing": read `logs/v2t.log` first, then run
`python tools/mic_state.py` (mute state; `--unmute` fixes) and `python tools/mic_probe.py`
(the actual signal level).

## Resource footprint — measured, not guessed (2026-11-23)

`tools/footprint_probe.py` drives the real worker over the pipe and samples CPU, RAM and threads.
Results, on the user's Ryzen 9 7940H (8 cores / 16 threads):

| Process / moment | Private RAM | Idle CPU | Threads |
|---|---|---|---|
| Controller, always-on | **2.3 MB** | 0.0 % | 5 |
| Worker after model load | 1091 MB | 0.0 % | 7 |
| After first decode (any length) | +210 MB once | — | 10 |
| After a 20 min take | 1569 MB | — | — |

- Idle CPU is **0.0 %** after load and after decode — the feared ggml thread-pool spin-wait does not
  happen. There is nothing to optimize there.
- Streaming throughput is **2.4× real-time**; `finalize` adds ~7 s constant. The earlier "~12×"
  figure was finalize-only and wrong.
- RAM growth is sub-linear, not the 2.8 MB/s first estimated.
- The controller buffer is a `std::vector` that grows via `insert`; no `reserve`, so the cap
  pre-allocates nothing. `buffer.clear()` after a take keeps capacity — `shrink_to_fit()` would give
  the ~77 MB of a 20 min take back to the OS.

**Conclusion: footprint is at its floor. The user explicitly decided to stop optimizing C and move
to functionality.** Do not re-run the footprint investigation unless asked.

**Update 2026-12-04 (the user asked):** the controller now gives memory back after startup and after
each take — the audio buffer is swapped empty (capacity freed) and the working set is trimmed with
`SetProcessWorkingSetSize(-1, -1)`. Task Manager's memory column went 5.5 MB → 0.4 MB idle, tasklist
16 MB → 2 MB. Pages come back on demand when a take starts.

## Change hotkey — built 2026-12-04

Tray right-click → *Change hotkey…* (greyed unless idle). The dialog takes 2–3 keys pressed
together; the combo must contain Ctrl/Alt/Win or be modifiers only. Enter saves, Esc cancels, 60 s
idle cancels. During capture the LL hook returns 1 for every key. `controller_test.py` step 7 drives
the whole flow with a temp config.

## Tray menu settings — built 2026-12-18

The user asked for: "?" on questions, word fixes, and "type last text again", all changed from the
tray like the hotkey. Then (same day) they asked for the menu to hold only **Settings… and Quit V2T**;
everything else lives in one Settings window (`src/platform/win32/settings_dialog.*`): Hotkey
Change… · Add ? to questions (on) · End other sentences with a full stop (off) · Word fixes Edit… ·
Last text Type again (closes the window, hands the focus back, types). The window only shows
state; the controller does the work and calls `refresh_settings()` on every change.
"?" rule: any comma-separated part of the bare last sentence, after openers (hello, okay, so, and,
but…), may carry the question — "Hello, what is my name" was the user's miss; on 250 logged takes
it adds 22 "?", no new false positives. Text pipeline per take: fillers → tidy →
`apply_word_fixes` → `punctuate_ending` → trailing space (`core/text.*`). The "?" rule only touches
a last sentence the model left without punctuation (it punctuates the others itself): on the
user's 244 logged takes the first version added 16 "?", 14 clearly right, 2 debatable.
"Type again" follows the foreground window with `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)`
(skipping the taskbar and V2T), hands the focus back after the menu, and types nothing if the
window did not come back. Settings are written with `set_config_entry` (one top-level entry,
nesting-aware). `--test-hooks` lets `tools/tray_menu_test.py` set the last text via WM_COPYDATA.

## The take-length question — open decision, not implemented

The 2-minute limit is **ours** (`max_buffer_seconds: 120` in config.json), not the engine's. The
engine streamed a **20 min** take successfully (9274 chars, no truncation, 1.57 GB, 2.4× realtime)
and returns `kErrInputTooLong` only beyond its own (untested) ceiling.

- The bug: in `on_audio()` the cap sets `overflow = true` and drops audio, but **nothing reads
  `overflow`** — past the cap, audio is lost silently.
- Stepping the cap 2.5 → 6 → 10 → 20 min dynamically was discussed and rejected as unnecessary:
  memory is already dynamic, so a stepped limit is behaviourally identical to a fixed 20 min cap.
- Chunking was proposed by the user. Pushed back with the measured data: no engine limit exists up
  to 20 min, chunking risks words cut at boundaries and lost context, and the simple fix is cheaper.
  **The user has not yet approved a final decision** — this is the open item to confirm.

A design was proposed (not approved): raise cap to 1200 s; on cap, auto-stop, transcribe and notify
instead of dropping; `shrink_to_fit()` after each take; fix the test corpus; optional tray
milestones at 5/10/15 min. Await the user's decision before implementing.

## Silero VAD — explained, not implemented

`transcribe.dll` already exports 17 VAD functions (`transcribe_vad_stream_feed`, `..._flush`,
`..._run`, etc.), and the model is already on disk at
`W:/TOOLS/portable app/Handy/resources/models/silero-vad-v6.2-F32.gguf` (1.2 MB, ggml F32).

VAD is a small network that labels each ~30 ms audio slice speech vs silence/noise. Handy feeds only
speech-labelled frames to Parakeet; V2T feeds everything. Feeding silence makes the decoder invent
words or lose its place — that difference is the ~1.56 % corpus WER gap. Wiring VAD in would also
skip decoding on silent takes. Two free extras later: auto-stop when speech ends, and end-of-speech
detection. The user asked for an explanation; **do not implement until asked**.

## Scope and standing offers

English only. Filler removal for uh / uhm / umm. No LLM post-processing, no speaker separation,
no translation, no chunked long-form.

Autostart at login was **requested and built on 2026-11-27**: release builds write HKCU `Run\V2T`
on every launch (never `StartupApproved`, so a Task Manager "Disable" sticks); dev builds (`build/`
next to `CMakeLists.txt`) never do. Same day: V2T.exe became a GUI-subsystem program (no console),
the worker is spawned with `CREATE_NO_WINDOW`, a `Local\V2T.Controller.SingleInstance` mutex allows
one copy, and the tray icon is promoted out of the overflow once via
`HKCU\Control Panel\NotifyIconSettings\<id>\IsPromoted` (set only if absent — the user's choice
wins). **`run_tests.sh` needs the user's V2T quit first**; the controller tests refuse otherwise.

Offered but not requested: Silero VAD in the live stream, an installer,
transcription history, voice commands ("new line"). Convenience and "D" items were deferred by the
user. Do not build any of them unprompted.

Also note: the Packet Tracer MCP server was removed from OpenCode's global config on 2026-11-23
(`C:/Users/SADI/.config/opencode/opencode.jsonc`) at the user's request; that is an environment
change, not part of this repo.
