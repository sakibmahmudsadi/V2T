#!/usr/bin/env python3
"""Tray menu and the Settings window.

Runs the real controller against a copy of config.json (the real one is never
touched) and clicks through the real windows:

  0. right-clicking the tray icon shows "Type again" (greyed: nothing typed
     yet), "Settings..." and "Quit V2T", nothing else;
  1. in Settings, "Add ? to questions" and "End other sentences with a full
     stop" switch and are saved, every other setting unchanged;
  2. Settings > Word fixes "Edit..." adds, updates and removes a word, and each
     change lands in config.json at once;
  3. Settings > "Type again" types the last text into the window the user was
     in, and nowhere else.

Usage:
    python tools/tray_menu_test.py [--app build/V2T.exe]
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from controller_test import (BM_CLICK, REPO, WM_COMMAND, key, read_log,  # noqa: E402
                             refuse_if_v2t_running, user32, wait_for_log, wait_until)

# From src/platform/win32/tray.h
SETTINGS = 1007
TRAY_CALLBACK = 0x8000 + 40  # WM_APP + 40
WM_RBUTTONUP = 0x0205
WM_CANCELMODE = 0x001F
MN_GETHMENU = 0x01E1
BM_GETCHECK = 0x00F0
LIST_ID = 101  # the list box in words_dialog.cpp
LBN_SELCHANGE = 1
LB_GETCOUNT = 0x018B
LB_SETCURSEL = 0x0186
WM_SETTEXT = 0x000C
WM_GETTEXT = 0x000D
WM_COPYDATA = 0x004A
WM_CLOSE = 0x0010
VK_F24 = 0x87

user32.SendMessageW.restype = ctypes.c_ssize_t
user32.FindWindowExW.restype = wt.HWND
user32.CreateWindowExW.restype = wt.HWND
user32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int,
                                   ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.HWND, wt.HMENU,
                                   wt.HINSTANCE, wt.LPVOID]
user32.GetForegroundWindow.restype = wt.HWND
user32.GetMenuItemCount.argtypes = [ctypes.c_void_p]
user32.GetMenuState.argtypes = [ctypes.c_void_p, wt.UINT, wt.UINT]
user32.GetMenuStringW.argtypes = [ctypes.c_void_p, wt.UINT, wt.LPWSTR, ctypes.c_int, wt.UINT]
user32.SetForegroundWindow.argtypes = [wt.HWND]


class COPYDATASTRUCT(ctypes.Structure):
    _fields_ = [("dwData", ctypes.c_size_t), ("cbData", wt.DWORD), ("lpData", ctypes.c_void_p)]


def send_text(window, message, text):
    buffer = ctypes.create_unicode_buffer(text)
    return user32.SendMessageW(window, message, 0, ctypes.cast(buffer, ctypes.c_void_p).value)


def get_text(window):
    buffer = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(window, WM_GETTEXT, 1024, ctypes.cast(buffer, ctypes.c_void_p).value)
    return buffer.value


class TargetWindow:
    """A plain Windows edit box in its own thread: the "app" the user types in."""

    def __init__(self):
        self.handle = None
        self.ready = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        self.ready.wait(5)

    def _run(self):
        WS_OVERLAPPEDWINDOW, WS_VISIBLE, ES_MULTILINE = 0x00CF0000, 0x10000000, 0x0004
        self.handle = user32.CreateWindowExW(0, "EDIT", "",
                                             WS_OVERLAPPEDWINDOW | WS_VISIBLE | ES_MULTILINE,
                                             200, 200, 500, 200, None, None, None, None)
        self.ready.set()
        msg = wt.MSG()
        while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
            user32.TranslateMessage(ctypes.byref(msg))
            user32.DispatchMessageW(ctypes.byref(msg))

    def bring_to_front(self):
        # Windows only lets the foreground app hand the foreground over;
        # sharing its input queue for a moment makes this test count as it.
        # (No key presses: an Alt tap would put the window in menu mode and
        # eat the first typed letter.)
        for attempt in range(5):
            foreground = user32.GetForegroundWindow()
            theirs = user32.GetWindowThreadProcessId(foreground, None)
            ours = ctypes.windll.kernel32.GetCurrentThreadId()
            if attempt > 0:
                # The process that sent the last input may also take it; F24
                # is a key nothing uses.
                key(VK_F24)
                key(VK_F24, up=True)
            user32.AttachThreadInput(ours, theirs, True)
            user32.ShowWindow(self.handle, 9)  # SW_RESTORE
            user32.SetForegroundWindow(self.handle)
            user32.SetFocus(self.handle)
            user32.AttachThreadInput(ours, theirs, False)
            if wait_until(lambda: user32.GetForegroundWindow() == self.handle, 1):
                return True
        return False

    def close(self):
        user32.PostMessageW(self.handle, WM_CLOSE, 0, 0)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", default=str(REPO / "build" / "V2T.exe"))
    args = parser.parse_args()
    app = Path(args.app)
    if not app.exists():
        sys.exit(f"error: the controller is not built ({app})")
    refuse_if_v2t_running()

    config = app.parent / "config_tray_test.json"
    base = json.loads((REPO / "config.json").read_text(encoding="utf-8"))
    base.pop("word_fixes", None)
    base.pop("question_marks", None)
    base.pop("full_stop", None)
    base["microphone"] = base.get("microphone", "")
    config.write_text(json.dumps(base, indent=2), encoding="utf-8")
    log_paths = [app.parent / "logs" / "v2t.log", REPO / "logs" / "v2t.log"]
    for path in log_paths:
        if path.exists():
            path.unlink()

    failures = 0

    def report(ok, what):
        nonlocal failures
        print(f"  {'ok  ' if ok else 'FAIL'} {what}")
        if not ok:
            failures += 1

    def saved():
        return json.loads(config.read_text(encoding="utf-8"))

    def others_kept():
        now = saved()
        return all(now.get(k) == v for k, v in base.items())

    process = subprocess.Popen([str(app), "--config", str(config), "--test-hooks"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    target = None
    try:
        started = wait_for_log(log_paths, "tray icon created", 10) and wait_until(
            lambda: user32.FindWindowW("V2TController", None))
        report(started, "the controller starts")
        controller = user32.FindWindowW("V2TController", None)

        # 0. the right-click menu: Type again, Settings and Quit, nothing else
        user32.PostMessageW(controller, TRAY_CALLBACK, 0, WM_RBUTTONUP)
        items = []
        type_again_greyed = False
        if wait_until(lambda: user32.FindWindowW("#32768", None), 3):
            popup = user32.FindWindowW("#32768", None)
            menu = user32.SendMessageW(popup, MN_GETHMENU, 0, 0)
            type_again_greyed = bool(
                user32.GetMenuState(ctypes.c_void_p(menu), 1006, 0) & 0x1)  # MF_GRAYED
            for position in range(user32.GetMenuItemCount(ctypes.c_void_p(menu))):
                name = ctypes.create_unicode_buffer(128)
                user32.GetMenuStringW(ctypes.c_void_p(menu), position, name, 128, 0x400)
                if name.value:
                    items.append(name.value)
            user32.PostMessageW(controller, WM_CANCELMODE, 0, 0)
            wait_until(lambda: not user32.FindWindowW("#32768", None), 3)
        report(items == ["Type again", "Settings...", "Quit V2T"] and type_again_greyed,
               f"the tray menu shows Type again (greyed), Settings and Quit ({items})")

        user32.PostMessageW(controller, WM_COMMAND, SETTINGS, 0)
        settings = wait_until(lambda: user32.FindWindowW("V2TSettings", None)) and \
            user32.FindWindowW("V2TSettings", None)
        report(bool(settings), "Settings... opens the Settings window")

        def button(text):
            return user32.FindWindowExW(settings, None, "Button", text)

        # 1. the punctuation switches
        questions = button("Add ? to questions")
        full_stop = button("End other sentences with a full stop")
        report(user32.SendMessageW(questions, BM_GETCHECK, 0, 0) == 1 and
               user32.SendMessageW(full_stop, BM_GETCHECK, 0, 0) == 0,
               "Settings shows the switches as they are (? on, full stop off)")
        user32.SendMessageW(questions, BM_CLICK, 0, 0)
        report(wait_for_log(log_paths, "question marks off", 3) and
               saved().get("question_marks") is False and others_kept(),
               "\"Add ? to questions\" turns off and is saved")
        user32.SendMessageW(questions, BM_CLICK, 0, 0)
        user32.SendMessageW(full_stop, BM_CLICK, 0, 0)
        report(wait_for_log(log_paths, "full stops on", 3) and
               saved().get("question_marks") is True and saved().get("full_stop") is True and
               others_kept(), "the full stop switch turns on, both saved")

        # 2. the Word fixes window
        user32.SendMessageW(button("Edit..."), BM_CLICK, 0, 0)
        dialog = wait_until(lambda: user32.FindWindowW("V2TWordFixes", None)) and \
            user32.FindWindowW("V2TWordFixes", None)
        report(bool(dialog), "Settings > Word fixes Edit... opens the Word fixes window")
        if dialog:
            heard = user32.FindWindowExW(dialog, None, "Edit", None)
            typed = user32.FindWindowExW(dialog, heard, "Edit", None)
            add = user32.FindWindowExW(dialog, None, "Button", "Add")
            remove = user32.FindWindowExW(dialog, None, "Button", "Remove")
            listbox = user32.FindWindowExW(dialog, None, "ListBox", None)

            def add_fix(left, right):
                send_text(heard, WM_SETTEXT, left)
                send_text(typed, WM_SETTEXT, right)
                user32.SendMessageW(add, BM_CLICK, 0, 0)

            add_fix("Jimini", "Gemini")
            add_fix("Google Collab ", "Colab")
            report(saved().get("word_fixes") == {"Jimini": "Gemini", "Google Collab": "Colab"}
                   and user32.SendMessageW(listbox, LB_GETCOUNT, 0, 0) == 2 and others_kept(),
                   "Add saves each word fix at once, every other setting unchanged")
            add_fix("jimini", "Gemini Pro")
            report(saved().get("word_fixes") == {"jimini": "Gemini Pro", "Google Collab": "Colab"},
                   "adding a word that is already there updates it")
            user32.SendMessageW(listbox, LB_SETCURSEL, 1, 0)
            user32.SendMessageW(dialog, WM_COMMAND, (LBN_SELCHANGE << 16) | LIST_ID, listbox)
            user32.SendMessageW(remove, BM_CLICK, 0, 0)
            report(saved().get("word_fixes") == {"jimini": "Gemini Pro"} and
                   user32.SendMessageW(listbox, LB_GETCOUNT, 0, 0) == 1,
                   "Remove deletes the selected word fix")
            send_text(heard, WM_SETTEXT, "  ")
            user32.SendMessageW(add, BM_CLICK, 0, 0)
            report(saved().get("word_fixes") == {"jimini": "Gemini Pro"},
                   "an empty word is refused")
            user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
            report(wait_until(lambda: not user32.FindWindowW("V2TWordFixes", None), 3),
                   "Close closes the window")

        # 3. Type again
        target = TargetWindow()
        in_front = target.bring_to_front()
        report(in_front, "a test window has the keyboard")
        again = button("Type again")
        report(not user32.IsWindowEnabled(again), "Type again is off before anything was typed")
        if in_front:
            text = "Hello again from V2T? "
            payload = text.encode("utf-8")
            data = COPYDATASTRUCT(0x5632544C, len(payload),
                                  ctypes.cast(ctypes.c_char_p(payload), ctypes.c_void_p).value)
            user32.SendMessageW(controller, WM_COPYDATA, 0, ctypes.addressof(data))
            report(wait_until(lambda: user32.IsWindowEnabled(again), 2),
                   "Type again turns on once there is a last text")
            user32.SendMessageW(again, BM_CLICK, 0, 0)
            report(wait_until(lambda: not user32.FindWindowW("V2TSettings", None), 3),
                   "Type again closes the Settings window")
            arrived = wait_until(lambda: get_text(target.handle) == text, 5)
            report(arrived, "\"Type last text again\" types it into the window you were in")
            if not arrived:
                print(f"       the window holds {get_text(target.handle)!r}")
                print(read_log(log_paths)[-600:])
        report("recording started" not in read_log(log_paths),
               "nothing in this test starts a take")
    finally:
        if target is not None:
            target.close()
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        if config.exists():
            config.unlink()

    print()
    if failures:
        print(f"FAILED: {failures} check(s)")
        return 1
    print("PASS: the tray menu settings work")
    return 0


if __name__ == "__main__":
    sys.exit(main())
