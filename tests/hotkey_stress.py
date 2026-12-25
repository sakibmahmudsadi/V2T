#!/usr/bin/env python3
"""Hotkey reliability: every press of the hotkey must start or stop a take.

The user found that the hotkey sometimes needed two presses, at the start or at
the end of a take. A press is held for about as long as a person holds it
(~80 ms), so the key releases arrive while the controller is opening or closing
the microphone. This runs many start/stop cycles and counts the presses the
app ignored.

Usage:
    python tests/hotkey_stress.py [--app build/V2T.exe] [--cycles 12]
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from controller_test import (REPO, VK_RCONTROL, VK_RMENU, find_mic_button, key,  # noqa: E402
                             read_log, refuse_if_v2t_running)


# A second low-level keyboard hook, installed BEFORE the app starts. Windows
# calls the newest hook first, so every key event reaches this one only after
# V2T's hook has returned: the gap between the event's own timestamp and its
# arrival here is how long V2T held up the keyboard. If V2T's thread is busy
# past the system's hook timeout, Windows drops the event for V2T, and V2T
# misses a key release -- the next hotkey press then does nothing.
class KBDLLHOOKSTRUCT(ctypes.Structure):
    _fields_ = [("vkCode", wt.DWORD), ("scanCode", wt.DWORD), ("flags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_void_p)]


HOOKPROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, ctypes.c_int, wt.WPARAM, wt.LPARAM)
_user32 = ctypes.WinDLL("user32", use_last_error=True)
_user32.SetWindowsHookExW.restype = ctypes.c_void_p
_user32.SetWindowsHookExW.argtypes = [ctypes.c_int, HOOKPROC, ctypes.c_void_p, wt.DWORD]
_user32.CallNextHookEx.restype = ctypes.c_ssize_t
_user32.CallNextHookEx.argtypes = [ctypes.c_void_p, ctypes.c_int, wt.WPARAM, wt.LPARAM]
_kernel32 = ctypes.WinDLL("kernel32")
_kernel32.GetTickCount.restype = wt.DWORD
delays_ms = []


def _watch(ready):
    def proc(code, w_param, l_param):
        if code == 0:
            info = ctypes.cast(l_param, ctypes.POINTER(KBDLLHOOKSTRUCT)).contents
            if info.vkCode in (VK_RCONTROL, VK_RMENU):
                delays_ms.append((_kernel32.GetTickCount() - info.time) & 0xFFFFFFFF)
        return _user32.CallNextHookEx(None, code, w_param, l_param)
    callback = HOOKPROC(proc)
    _user32.SetWindowsHookExW(13, callback, None, 0)  # WH_KEYBOARD_LL
    ready.set()
    msg = wt.MSG()
    while _user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        pass


def human_press(hold=0.08):
    key(VK_RCONTROL)
    time.sleep(0.03)
    key(VK_RMENU)
    time.sleep(hold)
    key(VK_RMENU, up=True)
    time.sleep(0.02)
    key(VK_RCONTROL, up=True)


def wait(predicate, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if predicate():
            return True
        time.sleep(0.05)
    return False


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", default=str(REPO / "build" / "V2T.exe"))
    parser.add_argument("--cycles", type=int, default=12)
    args = parser.parse_args()

    app = Path(args.app)
    if not app.exists():
        sys.exit(f"error: the controller is not built ({app})")
    refuse_if_v2t_running()
    log_paths = [app.parent / "logs" / "v2t.log", REPO / "logs" / "v2t.log"]
    for path in log_paths:
        if path.exists():
            path.unlink()

    ready = threading.Event()
    threading.Thread(target=_watch, args=(ready,), daemon=True).start()
    ready.wait(5)
    process = subprocess.Popen([str(app)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    missed_start = missed_stop = 0
    try:
        if not wait(lambda: "tray icon created" in read_log(log_paths), 10):
            sys.exit("error: the controller did not start")
        time.sleep(0.5)
        for cycle in range(args.cycles):
            # start: the mic button must appear after ONE press
            human_press()
            if not wait(find_mic_button, 1.5):
                missed_start += 1
                human_press()  # the second press the user had to make
                if not wait(find_mic_button, 1.5):
                    sys.exit(f"error: cycle {cycle}: no take started even after two presses")
            time.sleep(0.9)
            # stop: the take must end after ONE press
            done = read_log(log_paths).count("nothing was transcribed") + \
                read_log(log_paths).count("typed:")
            human_press()
            ended = lambda: (read_log(log_paths).count("nothing was transcribed") +  # noqa: E731
                             read_log(log_paths).count("typed:")) > done
            if not wait(ended, 12):
                missed_stop += 1
                human_press()
                if not wait(ended, 12):
                    sys.exit(f"error: cycle {cycle}: the take never ended")
            time.sleep(0.3)
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()

    total = 2 * args.cycles
    missed = missed_start + missed_stop
    print(f"  {'ok  ' if missed == 0 else 'FAIL'} {total - missed}/{total} presses acted on "
          f"(missed: {missed_start} to start, {missed_stop} to stop)")
    worst = max(delays_ms) if delays_ms else -1
    slow = worst > 100
    print(f"  {'FAIL' if slow else 'ok  '} V2T holds up key events by at most {worst} ms "
          f"(median {sorted(delays_ms)[len(delays_ms) // 2] if delays_ms else -1} ms, "
          f"{len(delays_ms)} events; must stay under 100 ms)")
    return 0 if missed == 0 and not slow else 1


if __name__ == "__main__":
    sys.exit(main())
