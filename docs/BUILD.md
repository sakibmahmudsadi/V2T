# Build V2T

You need Git Bash, MinGW-w64 g++ 14.2, CMake, Ninja, and Python (tests only).

## Build

1. Extract [V2T-windows-x64.zip](https://github.com/sakibmahmudsadi/V2T/releases/latest/download/V2T-windows-x64.zip). It has the speech engine and the model.
2. Run:

```bash
git clone https://github.com/sakibmahmudsadi/V2T.git
cd V2T
HANDY_DIR="/c/path/to/extracted/V2T/engine" bash tools/setup_engine.sh
cp config.example.json config.json    # set model_path to the .gguf in the extracted model folder
bash tools/build_release.sh
dist/V2T/V2T.exe
```

## Test

Quit V2T first: the tests press the real hotkey. They compare V2T with your own [Handy](https://github.com/cjpais/Handy) recordings.

```bash
python tools/snapshot_corpus.py    # once, copies the recordings
bash tests/run_tests.sh
```

## Publish

Run `bash tools/build_zip.sh`, then attach these to a GitHub release:

- `dist/V2T-windows-x64.zip`
- `dist/V2T-windows-x64.zip.sha256`
- `install/V2T-Setup.cmd`

## Settings

Most are in the Settings window. These are only in `config.json`, next to `V2T.exe`:

| Key | Default | Meaning |
|---|---|---|
| `model_path` | `""` | The `.gguf` file; empty uses the `model` folder |
| `backend` | `cpu` | `cpu` or `vulkan` |
| `microphone` | `""` | Part of the microphone's name; empty uses the Windows default |
| `cancel_key` | `esc` | Cancels a take |
| `model_unload_seconds` | `60` | How long the model stays loaded after a take |
| `max_buffer_seconds` | `1200` | Longest take, 1200 at most |
| `filler_removal` | `true` | Removes *uh*, *umm* and similar |
| `append_trailing_space` | `true` | Adds a space after the text |
| `auto_submit` | `false` | Presses Enter after the text |

## Problems

The log is `logs/v2t.log`, next to `V2T.exe`.

| Problem | Fix |
|---|---|
| No sound from the microphone | `python tools/mic_state.py --unmute`, or pick another one with `microphone` |
| Nothing is typed | The app runs as administrator; Windows blocks typing into it |
| `cannot load engine DLL` | Run `tools/setup_engine.sh` again |
