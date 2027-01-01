# V2T: Offline Voice Typing for Windows

<div align="center">
  <img src="docs/media/logo.svg" alt="V2T Logo" width="96" height="96">
</div>

Press a hotkey, talk, and your words are typed at the cursor in any app. The speech model runs on your own computer, and nothing is ever sent anywhere.

## Overview

V2T turns speech into typed text in three steps:

1. Press **Right Ctrl + Right Alt** and speak.
2. Press it again to stop.
3. The text appears where your cursor is: email, chat, Word, a code editor or a browser form.

Press **Esc** to cancel a take. V2T uses NVIDIA's **Parakeet Unified EN 0.6B** speech model, loaded from your disk.

## Features

- **Fully offline:** the programs link no networking library, and a test checks this
- **Light when idle:** about 0.4 MB of RAM (Task Manager) and 0 % CPU while it waits
- **Loads only when needed:** the model loads while you speak and closes 60 seconds after your last take
- **Long takes:** up to 20 minutes, using RAM only for the time you actually speak
- **Clean text:** removes *uh*, *uhm*, *umm* and similar filler words
- **Question marks:** adds a missing "?" when your last sentence is a question
- **Word fixes:** teach it the words it gets wrong, such as *Jimini → Gemini*
- **Type again:** types your last text again if it went to the wrong window
- **Your own hotkey:** press the 2 or 3 keys you want and save
- **Dark and light mode:** the windows and the tray menu follow your Windows setting
- **Starts with Windows:** can be turned off in Task Manager → *Startup apps*

## Screenshots

<div align="center">
  <table>
    <tr>
      <td align="center"><img src="docs/media/settings-dark.png" alt="Settings Dark Mode" width="400"/><br><b>Settings (Dark Mode)</b></td>
      <td align="center"><img src="docs/media/settings-light.png" alt="Settings Light Mode" width="400"/><br><b>Settings (Light Mode)</b></td>
    </tr>
    <tr>
      <td align="center"><img src="docs/media/word-fixes.png" alt="Word Fixes" width="400"/><br><b>Word Fixes</b></td>
      <td align="center"><img src="docs/media/change-hotkey.png" alt="Change Hotkey" width="400"/><br><b>Change Hotkey</b></td>
    </tr>
  </table>
</div>

The tray icon next to the clock shows what V2T is doing:

| Icon | State | Meaning |
|:---:|---|---|
| <img src="docs/media/tray-waiting.png" alt="V2T logo" width="32"> | Waiting | Ready for the hotkey |
| <img src="docs/media/tray-recording.png" alt="Sound bars" width="32"> | Recording | The bars move with your voice |
| <img src="docs/media/tray-working.png" alt="Three dots" width="32"> | Writing | Turning your speech into text |
| <img src="docs/media/tray-error.png" alt="Microphone with a red mark" width="32"> | Problem | Hover over it to see what is wrong, such as a muted microphone |

## System Architecture

```
V2T.exe (always running, very small)
    |--- Hotkey, microphone, tray icon, mic button
    |--- Types the text at the cursor
    |
    |  named pipe (audio out, text back)
    |
V2TWorker.exe (runs only while you dictate)
    |--- Holds the speech model (about 1.1 GB of RAM)
    |--- Transcribes while you speak
    |--- Exits 60 seconds after your last take
    |
transcribe.dll (speech engine from Handy)
    |--- Parakeet Unified EN 0.6B (.gguf)
```

The model lives in its own process, so all of its memory goes back to Windows when it exits.

## Requirements

| Component | Version | Purpose |
|---|---|---|
| Windows | 11 x64 (10 is untested) | Operating system |
| [Handy](https://github.com/cjpais/Handy) | with the Parakeet model downloaded | Provides the speech engine and the model file |
| MinGW-w64 g++ | 14.2 | C++17 compiler |
| CMake and Ninja | 3.20+ and 1.10+ | Build |
| Git Bash | any | Runs the scripts |
| Python | 3.9+ | Tests only |

## Installation and Setup

There is no installer yet, so V2T is built from source. Run these commands in Git Bash, with g++, CMake and Ninja on your `PATH`.

### 1. Clone the Repository

```bash
git clone https://github.com/sakibmahmudsadi/V2T.git
cd V2T
```

### 2. Copy the Speech Engine

Point `HANDY_DIR` at your Handy folder:

```bash
HANDY_DIR="/c/path/to/Handy" bash tools/setup_engine.sh
```

### 3. Create Your Configuration

```bash
cp config.example.json config.json
```

Open `config.json` and set `model_path` to your Parakeet `.gguf` file.

### 4. Build and Run

```bash
bash tools/build_release.sh
dist/V2T/V2T.exe
```

The finished app is in `dist/V2T/`. Rebuilding keeps your settings and log.

See [`docs/BUILD.md`](docs/BUILD.md) for the full build guide and troubleshooting.

## Usage

| Action | How |
|---|---|
| Start or stop a take | **Right Ctrl + Right Alt**, or click the mic button to stop |
| Cancel a take | **Esc** |
| Type the last text again | Right-click the tray icon → **Type again** |
| Change hotkey, punctuation or word fixes | Right-click the tray icon → **Settings…** |
| Quit | Right-click the tray icon → **Quit V2T** |

While you record, a small mic button sits at the edge of the screen. It is grey when the mic is quiet and green while it hears you.

## Configuration

The common options are in the Settings window. Everything is stored in `config.json` next to `V2T.exe`:

| Key | Default | Description |
|---|---|---|
| `model_path` | none | Path to the Parakeet `.gguf` file (required) |
| `engine_dir` | `""` | Folder with `transcribe.dll`; empty finds the `engine` folder by itself |
| `backend` | `cpu` | `cpu` or `vulkan` |
| `hotkey` | `["rctrl", "ralt"]` | Keys that start and stop a take |
| `cancel_key` | `esc` | Key that cancels a take |
| `microphone` | `""` | Part of the microphone's name; empty uses the Windows default |
| `model_unload_seconds` | `60` | How long the model stays loaded after a take |
| `max_buffer_seconds` | `1200` | Longest take in seconds (1200 at most). At the limit V2T stops and types the text |
| `filler_removal` | `true` | Remove *uh*, *umm* and similar words |
| `question_marks` | `true` | Add a missing "?" to a question |
| `full_stop` | `false` | Add a missing "." to other sentences |
| `word_fixes` | `{}` | Words to replace, such as `{"Jimini": "Gemini"}` |
| `append_trailing_space` | `true` | Add a space after the text |
| `auto_submit` | `false` | Press Enter after the text |
| `mic_button_edge` | `right` | Side of the screen for the mic button: `right` or `left` |

## Performance

Measured on a Ryzen 9 7940H laptop:

| Measurement | Result |
|---|---|
| RAM while waiting | about 0.4 MB (Task Manager) |
| RAM while the model is loaded | about 1.1 GB, up to about 1.6 GB on a 20-minute take |
| Model load time | about 1 second, while you are already speaking |
| Transcription speed | 2.4× faster than real time |
| Accuracy | Same words as Handy on all 5 test recordings |

## Project Structure

```
V2T/
├── src/
│   ├── controller/       V2T.exe
│   ├── worker/           V2TWorker.exe, also usable from the command line
│   ├── core/             Settings, text rules, audio files, pipe messages
│   ├── engine/           Connection to transcribe.dll
│   └── platform/win32/   Hotkey, microphone, typing, tray and windows
├── tests/                Test suites
├── tools/                Build, setup and microphone scripts
├── docs/                 Build guide and images
└── config.example.json   Settings template
```

## Testing

```bash
bash tests/run_tests.sh
```

This runs eleven suites. Quit V2T first, because the tests press the real hotkey. The accuracy tests compare V2T with your own Handy recordings, so run `python tools/snapshot_corpus.py` once before them.

## Limitations

- English only.
- The text is typed when you stop, not word by word.
- V2T cannot type into apps that run as administrator. This is a Windows rule.

## Credits

- [Handy](https://github.com/cjpais/Handy) by CJ Pais, for the `transcribe.dll` speech engine
- NVIDIA, for the Parakeet speech model

## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.

**Exception:** the speech engine from Handy and NVIDIA's Parakeet model are not part of this repository and have their own licenses.
