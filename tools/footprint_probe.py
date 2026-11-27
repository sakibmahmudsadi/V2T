#!/usr/bin/env python3
"""Measures the resource footprint of the worker process.

Answers three questions a task manager glance cannot:
  1. How much RAM is private (actually costs) vs file-backed (reclaimable)?
  2. Does the worker burn CPU while it sits idle after a decode?
     (ggml thread pools are known to spin-wait for work.)
  3. How many threads does it keep alive?

It drives the real worker over the same named pipe the controller uses:
load -> sample -> begin/feed/finalize -> sample for N seconds -> shutdown.

Usage:
    python tools/footprint_probe.py [--idle-seconds 15] [--file <wav>]
"""

import argparse
import ctypes
import ctypes.wintypes
import json
import struct
import subprocess
import sys
import time
import wave
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEFAULT_MODEL = (
    Path("C:/Users/SADI/.cache/huggingface/hub/models--handy-computer--parakeet-unified-en-0.6b-gguf"
         "/snapshots/7e948f21b7bdbac698d3318db9d350f1096f3b6c"
         "/parakeet-unified-en-0.6b-Q8_0.gguf")
)
DEFAULT_FILE = None  # resolved at runtime: Handy prunes old recordings


def newest_recording():
    recordings = Path("C:/Users/SADI/AppData/Roaming/com.pais.handy/recordings")
    wavs = sorted(recordings.glob("*.wav"), key=lambda p: p.stat().st_mtime)
    return wavs[-1] if wavs else None

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi")

PIPE_ACCESS_DUPLEX = 0x00000003
PIPE_TYPE_BYTE = 0x00000000
PIPE_READMODE_BYTE = 0x00000000
PIPE_WAIT = 0x00000000
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
TH32CS_SNAPTHREAD = 0x00000004


class PROCESS_MEMORY_COUNTERS_EX(ctypes.Structure):
    _fields_ = [
        ("cb", ctypes.wintypes.DWORD),
        ("PageFaultCount", ctypes.wintypes.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
        ("PrivateUsage", ctypes.c_size_t),
    ]


class THREADENTRY32(ctypes.Structure):
    _fields_ = [
        ("dwSize", ctypes.wintypes.DWORD),
        ("cntUsage", ctypes.wintypes.DWORD),
        ("th32ThreadID", ctypes.wintypes.DWORD),
        ("th32OwnerProcessID", ctypes.wintypes.DWORD),
        ("tpBasePri", ctypes.c_long),
        ("tpDeltaPri", ctypes.c_long),
        ("dwFlags", ctypes.wintypes.DWORD),
    ]


def process_cpu_seconds(pid):
    handle = kernel32.OpenProcess(0x0400, False, pid)  # PROCESS_QUERY_INFORMATION
    if not handle:
        return None
    creation = ctypes.wintypes.FILETIME()
    exit_t = ctypes.wintypes.FILETIME()
    kernel = ctypes.wintypes.FILETIME()
    user = ctypes.wintypes.FILETIME()
    ok = kernel32.GetProcessTimes(handle, ctypes.byref(creation), ctypes.byref(exit_t),
                                  ctypes.byref(kernel), ctypes.byref(user))
    kernel32.CloseHandle(handle)
    if not ok:
        return None

    def ft(f):
        return ((f.dwHighDateTime << 32) | f.dwLowDateTime) / 1e7

    return ft(kernel) + ft(user)


def process_memory(pid):
    handle = kernel32.OpenProcess(0x0400 | 0x0010, False, pid)  # + PROCESS_VM_READ
    if not handle:
        return None
    counters = PROCESS_MEMORY_COUNTERS_EX()
    counters.cb = ctypes.sizeof(counters)
    ok = kernel32.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb)
    kernel32.CloseHandle(handle)
    if not ok:
        return None
    return counters.WorkingSetSize, counters.PrivateUsage


def thread_count(pid):
    snapshot = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    if snapshot == INVALID_HANDLE_VALUE:
        return -1
    entry = THREADENTRY32()
    entry.dwSize = ctypes.sizeof(entry)
    count = 0
    if kernel32.Thread32First(snapshot, ctypes.byref(entry)):
        while True:
            if entry.th32OwnerProcessID == pid:
                count += 1
            if not kernel32.Thread32Next(snapshot, ctypes.byref(entry)):
                break
    kernel32.CloseHandle(snapshot)
    return count


def write_frame(handle, kind, payload):
    header = struct.pack("<II", len(payload), kind)
    assert kernel32.WriteFile(handle, header, 8, None, None)
    if payload:
        assert kernel32.WriteFile(handle, payload, len(payload), None, None)


def read_exact(handle, count):
    buffer = ctypes.create_string_buffer(count)
    read = ctypes.wintypes.DWORD(0)
    assert kernel32.ReadFile(handle, buffer, count, ctypes.byref(read), None)
    if read.value != count:
        raise EOFError("short read")
    return buffer.raw[:count]


def read_json(handle):
    length, kind = struct.unpack("<II", read_exact(handle, 8))
    assert kind == 1
    return json.loads(read_exact(handle, length).decode("utf-8"))


def load_pcm(path):
    with wave.open(str(path)) as wav:
        assert wav.getsampwidth() == 2
        channels = wav.getnchannels()
        rate = wav.getframerate()
        frames = wav.readframes(wav.getnframes())
    samples = struct.unpack(f"<{len(frames) // 2}h", frames)
    if channels == 2:
        samples = samples[::2]
    pcm = [s / 32768.0 for s in samples]
    if rate != 16000:
        # naive decimation/interpolation is fine for a footprint measurement
        step = rate / 16000.0
        pcm = [pcm[int(i * step)] for i in range(int(len(pcm) / step))]
    return pcm


def sample_cpu(pid, seconds, label):
    before = process_cpu_seconds(pid)
    start = time.time()
    time.sleep(seconds)
    after = process_cpu_seconds(pid)
    wall = time.time() - start
    if before is None or after is None:
        print(f"  {label}: cannot read CPU")
        return
    cpu = (after - before) / wall * 100.0
    print(f"  {label}: {cpu:6.1f}% of one core over {wall:.1f} s")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--worker", default=str(REPO / "build" / "V2TWorker.exe"))
    parser.add_argument("--model", default=str(DEFAULT_MODEL))
    parser.add_argument("--file", default=None)
    parser.add_argument("--idle-seconds", type=float, default=15.0)
    args = parser.parse_args()

    audio_path = Path(args.file) if args.file else newest_recording()
    if audio_path is None or not audio_path.exists():
        sys.exit("no recording found to feed the worker")
    print(f"audio  : {audio_path.name}")

    pipe_name = "v2t-footprint"
    handle = kernel32.CreateNamedPipeW(
        f"\\\\.\\pipe\\{pipe_name}", PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, None)
    if handle == INVALID_HANDLE_VALUE:
        sys.exit(f"cannot create pipe: {ctypes.get_last_error()}")

    process = subprocess.Popen([args.worker, "--serve", "--pipe", pipe_name],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    pid = process.pid
    try:
        connected = kernel32.ConnectNamedPipe(handle, None)
        if not connected and ctypes.get_last_error() != 535:
            sys.exit(f"worker did not connect: {ctypes.get_last_error()}")

        write_frame(handle, 1, json.dumps({"cmd": "load", "model": args.model}).encode())
        reply = read_json(handle)
        if not reply.get("ok"):
            sys.exit(f"load failed: {reply.get('error')}")
        print(f"model load: {reply.get('load_ms', 0):.0f} ms")

        ws, private = process_memory(pid)
        print(f"\nafter load (idle):")
        print(f"  working set : {ws / 1e6:8.1f} MB")
        print(f"  private     : {private / 1e6:8.1f} MB   <- the part that actually costs RAM")
        print(f"  threads     : {thread_count(pid)}")
        sample_cpu(pid, 3.0, "CPU while idle after load")

        pcm = load_pcm(audio_path)
        write_frame(handle, 1, json.dumps({"cmd": "begin"}).encode())
        read_json(handle)
        frame = 512
        for offset in range(0, len(pcm), frame):
            chunk = pcm[offset:offset + frame]
            write_frame(handle, 2, struct.pack(f"<{len(chunk)}f", *chunk))
        t0 = time.time()
        write_frame(handle, 1, json.dumps({"cmd": "finalize"}).encode())
        reply = read_json(handle)
        finalize_ms = (time.time() - t0) * 1000.0
        print(f"\ndecode of {len(pcm) / 16000:.1f} s audio: "
              f"{finalize_ms:.0f} ms -> {reply.get('text', '')!r}")

        ws, private = process_memory(pid)
        print(f"\nafter decode:")
        print(f"  working set : {ws / 1e6:8.1f} MB")
        print(f"  private     : {private / 1e6:8.1f} MB")
        print(f"  threads     : {thread_count(pid)}")
        sample_cpu(pid, args.idle_seconds,
                   f"CPU while idle after decode ({args.idle_seconds:.0f} s window)")

        write_frame(handle, 1, json.dumps({"cmd": "shutdown"}).encode())
        read_json(handle)
    finally:
        kernel32.CloseHandle(handle)
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
