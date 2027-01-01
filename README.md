# V2T: Offline Voice Typing for Windows

<div align="center">
  <img src="docs/media/logo.svg" alt="V2T Logo" width="96" height="96">
</div>

Speak English, and V2T types it in any app. Free and fully offline.

## Features

- **Private:** your voice never leaves your PC
- **Light:** about 0.4 MB of RAM while it waits
- **Long takes:** up to 20 minutes
- **Clean text:** removes *uh* and *umm*, adds missing question marks
- **Word fixes:** teach it the words it gets wrong
- **Your own hotkey**
- **Dark and light mode**

## Install

Download [**V2T-Setup.cmd**](https://github.com/sakibmahmudsadi/V2T/releases/latest/download/V2T-Setup.cmd) and double-click it. Or paste this in PowerShell:

```powershell
irm https://raw.githubusercontent.com/sakibmahmudsadi/V2T/main/install/install.ps1 | iex
```

Or [download the zip](https://github.com/sakibmahmudsadi/V2T/releases/latest/download/V2T-windows-x64.zip).

Press **Right Ctrl + Right Alt** to start talking, and again to stop.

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

## Tray Icon

| Dark | Light | State | Meaning |
|:---:|:---:|---|---|
| <img src="docs/media/tray-waiting.png" alt="V2T logo" width="40"> | <img src="docs/media/tray-waiting-light.png" alt="V2T logo" width="40"> | **Waiting** | Ready |
| <img src="docs/media/tray-recording.png" alt="Sound bars" width="40"> | <img src="docs/media/tray-recording-light.png" alt="Sound bars" width="40"> | **Recording** | Listening to you |
| <img src="docs/media/tray-working.png" alt="Three dots" width="40"> | <img src="docs/media/tray-working-light.png" alt="Three dots" width="40"> | **Transcribing** | Writing your text |
| <img src="docs/media/tray-error.png" alt="Microphone with a red mark" width="40"> | <img src="docs/media/tray-error-light.png" alt="Microphone with a red mark" width="40"> | **Problem** | Hover over it to see why |

## Credits

Speech engine from [Handy](https://github.com/cjpais/Handy), model by NVIDIA ([licenses](docs/THIRD_PARTY.txt)).

[Build from source](docs/BUILD.md) · [MIT License](LICENSE)
