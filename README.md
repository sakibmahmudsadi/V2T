<p align="center">
  <img src="docs/media/logo.svg" width="96" height="96" alt="V2T logo">
</p>

<h1 align="center">V2T</h1>

<p align="center">
  <b>Offline voice typing for Windows.</b><br>
  Press a hotkey, talk, and your words are typed at the cursor, in any app.<br>
  The speech model runs on your own computer. Nothing is ever sent anywhere.
</p>

---

## What it does

- **Press Right Ctrl + Right Alt, speak, press again.** The text appears where your cursor is: email,
  chat, Word, a code editor, a browser form. Esc cancels.
- **Fully offline.** Transcription uses NVIDIA's **Parakeet Unified EN 0.6B** model on your disk. The
  binaries contain no networking code at all (`tools/audit.py` checks the import tables).
- **Clean text.** Filler words (*uh, uhm, umm, hmm, …*) are removed before typing.
- **Shows what it is doing.** A small icon next to the clock: the V2T logo while it waits, sound bars
  that move with your voice while it listens, pulsing dots while it writes. A red **!** with a tooltip
  if something is wrong, such as a muted microphone.
- **Questions end with "?".** When the model leaves the last sentence bare, *"Does it make the app
  heavy"* becomes *"Does it make the app heavy?"*. A full stop for other sentences is one click away.
- **Word fixes.** Teach it the words it gets wrong: *Jimini → Gemini*, *Google Collab → Colab*.
- **Type it again.** Text landed in the wrong window? **Type again** puts it where you are.
- **Your shortcut.** Change the hotkey by pressing the 2–3 keys you want.
- **One Settings window.** Right-click the tray icon → **Settings…**: hotkey, punctuation, word
  fixes and Type again in one place, every change saved at once.
- **Out of the way.** Starts with Windows, opens no window, and uses **under 1 MB** (Task Manager)
  while it waits. The model loads only when you speak and is released 60 seconds after your last take.

## How a take works

1. Press the hotkey. Recording starts at once; the model loads in the background meanwhile, so you
   never wait for it.
2. A small mic button docks to the right edge of the screen: **grey** when the mic is quiet,
   **green** while your voice is arriving.
3. Press the hotkey again (or click the button). The text is typed at the cursor with `SendInput`;
   the clipboard is never touched.

The next take starts instantly: the model stays loaded for 60 seconds after each take.

## Install

V2T is built from source; there is no installer yet.

**You need:** Windows 11 x64 (10 should work; untested), MinGW-w64 g++ 14 with CMake and Ninja,
Python 3 for the tests, and an install of
[Handy](https://github.com/cjpais/Handy) with the Parakeet model downloaded (V2T reuses Handy's
`transcribe.dll` engine and the GGUF model file).

```bash
HANDY_DIR=/path/to/Handy bash tools/setup_engine.sh   # copy transcribe.dll + DLLs out of Handy
cp config.example.json config.json                    # then set model_path to your .gguf
bash tools/build_release.sh                           # -> dist/V2T/
dist/V2T/V2T.exe
```

The full guide, with prerequisites, every option and troubleshooting, is **[BUILD.md](BUILD.md)**.

After the first launch V2T starts with Windows. To stop that, use Task Manager → *Startup apps* →
V2T → *Disable*. To quit, right-click the tray icon → *Quit V2T*.

## Settings

`config.json`, next to `V2T.exe`:

| Key | Meaning | Default |
|---|---|---|
| `model_path` | the Parakeet `.gguf` file | — |
| `engine_dir` | folder with `transcribe.dll` | `engine/` next to the exe |
| `backend` | `cpu` or `vulkan` | `cpu` |
| `hotkey` | keys that start and stop a take (also set from the tray menu) | `["rctrl", "ralt"]` |
| `microphone` | part of the input device's name; `""` = the Windows default | `""` |
| `cancel_key` | cancels the current take | `esc` |
| `model_unload_seconds` | how long the model stays loaded after a take | `60` |
| `max_buffer_seconds` | longest take, in seconds (at most 1200 = 20 min); at the limit the take stops, is typed, and a notification says so | `1200` |
| `filler_removal` | remove *uh / umm / …* | `true` |
| `question_marks` | "?" when the last sentence is a bare question (also in Settings) | `true` |
| `full_stop` | "." when it is a bare statement (also in Settings) | `false` |
| `word_fixes` | words to replace, e.g. `{"Jimini": "Gemini"}` (Settings → Word fixes) | `{}` |
| `append_trailing_space` | add a space after the typed text | `true` |
| `auto_submit` | press Enter after the text | `false` |
| `mic_button_edge` | `right` or `left` | `right` |

## Measured

On a Ryzen 9 7940H laptop:

| | |
|---|---|
| Waiting for the hotkey | **0.4 MB** (Task Manager), 0 % CPU |
| While the model is loaded | ~1.05 GB, released 60 s after the last take |
| Model load | ~1 s, hidden behind the recording |
| Speed | 2.4× faster than real time while streaming |
| Accuracy | 0.00 % word error rate against Handy's own transcripts on the test recordings |
| Binaries | 3.0 MB + 0.9 MB, no runtime dependencies, no networking DLL |

## How it is built

```
V2T.exe          always on, tiny: hotkey hook, microphone, tray icon, mic button, typing
   │  named pipe
   ▼
V2TWorker.exe    holds the Parakeet model while you dictate; exits when idle
   └─ transcribe.dll → ggml → Parakeet (RNN-T, live streaming decode)
```

Two processes keep the always-on part small: the 1 GB model lives only in the worker, which is
started on your first take and exits a minute after your last.

```
src/core/            portable logic: JSON, config, IPC framing, WAV, text rules, tray artwork
src/engine/          the transcribe.dll binding
src/platform/win32/  hotkey, audio capture, typing, tray, mic button, hotkey dialog
src/controller/      V2T.exe
src/worker/          V2TWorker.exe (also a command line transcriber)
tools/               build, tests, audits
```

Tests: `bash tools/run_tests.sh` runs eleven suites (quit V2T first; they press the real hotkey).
Contributor notes are in [AGENTS.md](AGENTS.md).

## Limitations

- English only.
- The text is typed when you stop, not word by word while you speak.
- Windows running as administrator cannot receive the typed text (a Windows rule for `SendInput`).
- A take lasts up to 20 minutes (`max_buffer_seconds`). At the limit V2T stops, types what you
  said and tells you; press the hotkey to go on.

## Credits

- [Handy](https://github.com/cjpais/Handy) by CJ Pais, whose `transcribe.dll` engine V2T loads.
- NVIDIA's Parakeet speech model, in the GGUF build published for Handy.
