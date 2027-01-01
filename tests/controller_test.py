#!/usr/bin/env python3
"""Controller smoke test.

Starts the real controller, injects Right Ctrl + Right Alt (a synthetic
keystroke is seen by the low-level hook exactly like a real one), and checks
that:

  1. the controller starts and installs the hook,
  2. the hotkey starts a take (the hidden window's title says so),
  3. pressing it again stops the recording and the button goes away,
  4. the log records the state transitions.

The audio path itself is covered by tests/ipc_test.py with a real recording.

Usage:
    python tests/controller_test.py [--app build/V2T.exe]
"""

import argparse
import ctypes
import ctypes.wintypes
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.FindWindowW.restype = ctypes.wintypes.HWND
user32.FindWindowW.argtypes = [ctypes.wintypes.LPCWSTR, ctypes.wintypes.LPCWSTR]
user32.IsWindowVisible.restype = ctypes.wintypes.BOOL
user32.IsWindowVisible.argtypes = [ctypes.wintypes.HWND]

KEYEVENTF_KEYUP = 0x0002
KEYEVENTF_EXTENDEDKEY = 0x0001
INPUT_KEYBOARD = 1
VK_RCONTROL = 0xA3
VK_RMENU = 0xA5
VK_ESCAPE = 0x1B


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", ctypes.wintypes.WORD), ("wScan", ctypes.wintypes.WORD),
                ("dwFlags", ctypes.wintypes.DWORD), ("time", ctypes.wintypes.DWORD),
                ("dwExtraInfo", ctypes.POINTER(ctypes.wintypes.ULONG))]


class INPUTUNION(ctypes.Union):
    _fields_ = [("ki", KEYBDINPUT), ("padding", ctypes.c_byte * 32)]


class INPUT(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("type", ctypes.wintypes.DWORD), ("u", INPUTUNION)]


user32.SendInput.restype = ctypes.wintypes.UINT
user32.SendInput.argtypes = [ctypes.wintypes.UINT, ctypes.POINTER(INPUT), ctypes.c_int]


def key(vk, up=False):
    flags = KEYEVENTF_EXTENDEDKEY | (KEYEVENTF_KEYUP if up else 0)
    event = INPUT(type=INPUT_KEYBOARD)
    event.ki = KEYBDINPUT(wVk=vk, wScan=0, dwFlags=flags, time=0, dwExtraInfo=None)
    sent = user32.SendInput(1, ctypes.byref(event), ctypes.sizeof(INPUT))
    return sent == 1


def press_combo():
    key(VK_RCONTROL)
    key(VK_RMENU)
    time.sleep(0.05)
    key(VK_RMENU, up=True)
    key(VK_RCONTROL, up=True)


def read_log(log_paths):
    text = ""
    for path in log_paths:
        if path.exists():
            text += path.read_text(encoding="utf-8", errors="replace")
    return text


def wait_for_log(log_paths, needle, timeout=15.0):
    """Waits until `needle` shows up in the log (the app is idle again)."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if needle in read_log(log_paths):
            return True
        time.sleep(0.2)
    return False


def take_running():
    """True while the controller records or transcribes.

    Its hidden window carries the state as its title: waiting, recording or
    transcribing.
    """
    handle = user32.FindWindowW("V2TController", None)
    if not handle:
        return False
    title = ctypes.create_unicode_buffer(32)
    user32.GetWindowTextW(ctypes.c_void_p(handle), title, 32)
    return title.value in ("recording", "transcribing")


def refuse_if_v2t_running() -> None:
    """Stop early when the user's own V2T is running.

    The controller allows one copy per session, so the test's copy would exit
    at once; and the test presses the real hotkey, which the user's copy would
    act on (record, then type into whatever window has focus).
    """
    listing = subprocess.run(["tasklist", "/FI", "IMAGENAME eq V2T.exe", "/FO", "CSV", "/NH"],
                             capture_output=True, text=True).stdout
    if "V2T.exe" in listing:
        sys.exit("error: V2T is already running — quit it first "
                 "(right-click its tray icon > Quit V2T), then run the tests again")


VK_RSHIFT = 0xA1
WM_COMMAND = 0x0111
BM_CLICK = 0x00F5
TRAY_COMMAND_HOTKEY = 1002  # kTrayCommandHotkey in src/platform/win32/tray.h

user32.FindWindowExW.restype = ctypes.wintypes.HWND
user32.FindWindowExW.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.HWND,
                                 ctypes.wintypes.LPCWSTR, ctypes.wintypes.LPCWSTR]
user32.PostMessageW.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.UINT,
                                ctypes.wintypes.WPARAM, ctypes.wintypes.LPARAM]
user32.SendMessageW.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.UINT,
                                ctypes.wintypes.WPARAM, ctypes.wintypes.LPARAM]
user32.IsWindowEnabled.argtypes = [ctypes.wintypes.HWND]


def wait_until(predicate, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if predicate():
            return True
        time.sleep(0.1)
    return False


def check_hotkey_dialog(app: Path, log_paths) -> int:
    """Tray menu > Change hotkey: capture Right Ctrl + Right Shift, Save, use it.

    Runs against a copy of config.json so the real one is never touched, and
    checks that only "hotkey" changed in it.
    """
    import json
    config = app.parent / "config_hotkey_test.json"
    base = json.loads((REPO / "config.json").read_text(encoding="utf-8"))
    base["microphone"] = base.get("microphone", "")
    config.write_text(json.dumps(base, indent=2), encoding="utf-8")
    failures = 0

    def report(ok, what):
        nonlocal failures
        print(f"  {'ok  ' if ok else 'FAIL'} {what}")
        if not ok:
            failures += 1

    for path in log_paths:  # the first run's lines must not satisfy the waits below
        if path.exists():
            path.unlink()
    process = subprocess.Popen([str(app), "--config", str(config)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        started = wait_for_log(log_paths, "tray icon created", 10) and wait_until(
            lambda: user32.FindWindowW("V2TController", None))
        report(started, "a second run starts cleanly")
        controller = user32.FindWindowW("V2TController", None)
        user32.PostMessageW(controller, WM_COMMAND, TRAY_COMMAND_HOTKEY, 0)
        dialog = None
        if wait_until(lambda: user32.FindWindowW("V2THotkeyDialog", None)):
            dialog = user32.FindWindowW("V2THotkeyDialog", None)
        report(bool(dialog), "the menu opens the Change hotkey window")
        if dialog:
            key(VK_RCONTROL)
            key(VK_RSHIFT)
            time.sleep(0.1)
            key(VK_RSHIFT, up=True)
            key(VK_RCONTROL, up=True)
            save = user32.FindWindowExW(dialog, None, "Button", "Save")
            enabled = wait_until(lambda: save and user32.IsWindowEnabled(save), 3)
            report(enabled, "pressing Right Ctrl + Right Shift offers it")
            if enabled:
                user32.SendMessageW(save, BM_CLICK, 0, 0)
            changed = wait_for_log(log_paths, "hotkey changed to Right Ctrl + Right Shift", 5)
            report(changed, "Save applies the new hotkey")
            saved = json.loads(config.read_text(encoding="utf-8"))
            others_kept = all(saved.get(k) == v for k, v in base.items() if k != "hotkey")
            report(saved.get("hotkey") == ["rctrl", "rshift"] and others_kept,
                   "config.json gets the new hotkey, every other setting unchanged")

            press_combo()  # the old Right Ctrl + Right Alt must do nothing now
            report(not wait_until(take_running, 1.5), "the old hotkey no longer starts a take")
            key(VK_RCONTROL)
            key(VK_RSHIFT)
            time.sleep(0.05)
            key(VK_RSHIFT, up=True)
            key(VK_RCONTROL, up=True)
            report(wait_until(take_running, 5), "the new hotkey starts a take")
            time.sleep(0.8)
            key(VK_RCONTROL)
            key(VK_RSHIFT)
            time.sleep(0.05)
            key(VK_RSHIFT, up=True)
            key(VK_RCONTROL, up=True)
            wait_until(lambda: not take_running(), 10)
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        if config.exists():
            config.unlink()
    return failures


def check_take_limit(app: Path, log_paths) -> int:
    """With max_buffer_seconds = 5, a take left running stops on its own."""
    import json
    config = app.parent / "config_limit_test.json"
    base = json.loads((REPO / "config.json").read_text(encoding="utf-8"))
    base["max_buffer_seconds"] = 5
    config.write_text(json.dumps(base, indent=2), encoding="utf-8")
    failures = 0

    def report(ok, what):
        nonlocal failures
        print(f"  {'ok  ' if ok else 'FAIL'} {what}")
        if not ok:
            failures += 1

    for path in log_paths:
        if path.exists():
            path.unlink()
    process = subprocess.Popen([str(app), "--config", str(config)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for_log(log_paths, "tray icon created", 10)
        press_combo()
        report(wait_until(take_running, 5), "a take starts (limit set to 5 s)")
        started = time.monotonic()
        stopped = wait_for_log(log_paths, "reached the 5-second limit", 12)
        took = time.monotonic() - started
        report(stopped and 4.0 <= took <= 9.0,
               f"the take stops by itself at the limit ({took:.1f} s)")
        report(wait_until(lambda: not take_running(), 30),
               "the take is transcribed, not dropped")
        # Idle again: the hotkey starts a new take as usual
        finished = wait_until(lambda: "typed:" in read_log(log_paths) or
                              "nothing was transcribed" in read_log(log_paths), 60)
        press_combo()
        report(finished and wait_until(take_running, 5), "the next take starts normally")
        time.sleep(0.8)
        press_combo()
        wait_until(lambda: not take_running(), 10)
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        if config.exists():
            config.unlink()
    return failures


def check_no_microphone(app: Path, log_paths) -> int:
    """When the microphone cannot be opened, the model must not be loaded."""
    import json
    config = app.parent / "config_nomic_test.json"
    base = json.loads((REPO / "config.json").read_text(encoding="utf-8"))
    base["microphone"] = "no such microphone (V2T test)"
    config.write_text(json.dumps(base, indent=2), encoding="utf-8")
    failures = 0

    def report(ok, what):
        nonlocal failures
        print(f"  {'ok  ' if ok else 'FAIL'} {what}")
        if not ok:
            failures += 1

    for path in log_paths:
        if path.exists():
            path.unlink()
    process = subprocess.Popen([str(app), "--config", str(config)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for_log(log_paths, "tray icon created", 10)
        press_combo()
        report(wait_for_log(log_paths, "cannot start the microphone", 5),
               "a microphone that cannot be opened is reported")
        loaded = wait_for_log(log_paths, "model ready", 6)
        report(not loaded, "the model is not loaded without a microphone")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        if config.exists():
            config.unlink()
    return failures


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", default=str(REPO / "build" / "V2T.exe"))
    args = parser.parse_args()

    app = Path(args.app)
    if not app.exists():
        sys.exit(f"error: the controller is not built ({app})")
    refuse_if_v2t_running()

    log_paths = [app.parent / "logs" / "v2t.log", REPO / "logs" / "v2t.log"]
    for path in log_paths:
        if path.exists():
            path.unlink()

    print(f"controller: {app}")
    process = subprocess.Popen([str(app)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               text=True)
    failures = 0
    try:
        time.sleep(1.5)
        if process.poll() is not None:
            out, err = process.communicate()
            sys.exit(f"error: the controller exited immediately ({process.returncode})\n"
                     f"{out}\n{err}")

        # 1. the hotkey starts a take
        press_combo()
        appeared = False
        for _ in range(40):
            time.sleep(0.1)
            if take_running():
                appeared = True
                break
        print(f"  {'ok  ' if appeared else 'FAIL'} the hotkey starts a take")
        if not appeared:
            failures += 1

        # 2. pressing it again stops the recording
        time.sleep(1.5)
        press_combo()
        disappeared = False
        for _ in range(60):
            time.sleep(0.1)
            if not take_running():
                disappeared = True
                break
        print(f"  {'ok  ' if disappeared else 'FAIL'} the hotkey again ends the take")
        if not disappeared:
            failures += 1

        # 3. a second take reuses the worker: the model must NOT be loaded
        #    again (that is the difference between 1 s and 1.3 s of waiting,
        #    and a gigabyte of re-allocation).
        #    The app has to be idle again before the hotkey means anything,
        #    so wait for the first take to be finished.
        wait_for_log(log_paths, "nothing was transcribed")
        press_combo()
        time.sleep(2.0)
        press_combo()
        wait_for_log(log_paths, "reusing the worker")

        log = read_log(log_paths)
        reused = "reusing the worker" in log
        loads = log.count("model ready")
        print(f"  {'ok  ' if reused else 'FAIL'} the second take reuses the loaded model")
        if not reused:
            failures += 1
        print(f"  {'ok  ' if loads <= 1 else 'FAIL'} the model is loaded only once ({loads}x)")
        if loads > 1:
            failures += 1

        # 4. the log records what happened
        time.sleep(0.5)
        log = read_log(log_paths)
        started = "recording started" in log
        print(f"  {'ok  ' if started else 'FAIL'} the log records the recording")
        if not started:
            failures += 1
            print(log[-800:])

        # 5. the tray icon is there, so the app is visible in the notification
        #    area even when nothing is happening
        tray = "tray icon created" in log
        print(f"  {'ok  ' if tray else 'FAIL'} the tray icon is created")
        if not tray:
            failures += 1
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()

    # 6. stopping the microphone delivers only what was recorded. Stale
    #    buffers replayed on stop made the last words of a take come out twice.
    check = subprocess.run([str(app), "--capture-check"], capture_output=True, text=True,
                           timeout=30)
    clean = check.returncode == 0
    detail = check.stderr.strip().splitlines()[0] if check.stderr.strip() else "no output"
    print(f"  {'ok  ' if clean else 'FAIL'} stopping the microphone replays nothing ({detail})")
    if not clean:
        failures += 1

    # 7. the tray menu's Change hotkey window records, saves and applies a new combo
    failures += check_hotkey_dialog(app, log_paths)

    # 8. at the take limit the take stops by itself and is transcribed; past
    #    the limit audio used to be dropped silently
    failures += check_take_limit(app, log_paths)

    # 9. no microphone, no model: a failed start used to load ~1.1 GB anyway
    failures += check_no_microphone(app, log_paths)

    print()
    if failures:
        print(f"FAILED: {failures} check(s)")
        return 1
    print("PASS: the controller reacts to the hotkey")
    return 0


if __name__ == "__main__":
    sys.exit(main())
