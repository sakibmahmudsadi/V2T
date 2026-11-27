#!/usr/bin/env python3
"""Renders the mic button and the tray icons and checks they are real images.

The button and the tray icon are the app's only visible elements, so a broken
icon has to be caught by a test rather than by the user.

Usage:
    python tools/icon_test.py [--app build/V2T.exe]
"""

import argparse
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent


def read_bmp(path: Path):
    """(width, height, rows of (r, g, b) tuples) of a 24-bit BMP."""
    data = path.read_bytes()
    if data[:2] != b"BM":
        sys.exit(f"error: {path.name} is not a bitmap")
    width = struct.unpack_from("<i", data, 18)[0]
    height = abs(struct.unpack_from("<i", data, 22)[0])
    offset = struct.unpack_from("<I", data, 10)[0]
    stride = ((width * 3 + 3) // 4) * 4
    rows = []
    for y in range(height):
        row = data[offset + y * stride: offset + y * stride + width * 3]
        rows.append([(row[x * 3 + 2], row[x * 3 + 1], row[x * 3]) for x in range(width)])
    return width, height, rows


def check_tray_icons(stem: Path) -> None:
    """Each tray glyph must stand out from its taskbar, in both themes."""
    for theme, background in (("", (32, 32, 32)), (".light", (243, 243, 243))):
        for state in ("waiting", "recording", "working", "error"):
            path = Path(f"{stem}.{state}{theme}.bmp")
            if not path.exists():
                sys.exit(f"error: the tray icon {path.name} was not rendered")
            width, height, rows = read_bmp(path)
            lit = sum(1 for row in rows for pixel in row
                      if max(abs(c - b) for c, b in zip(pixel, background)) > 100)
            share = lit / (width * height)
            print(f"  tray {state + theme:<16} {width}x{height}, {share:5.1%} glyph")
            # The outlined mic covers ~25 %, a full disc ~60 %; under 8 % is a
            # blank or a glyph drawn in the taskbar's own colour.
            if share < 0.08:
                sys.exit(f"error: the tray icon {path.name} looks empty")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", default=str(REPO / "build" / "V2T.exe"))
    args = parser.parse_args()

    app = Path(args.app)
    if not app.exists():
        sys.exit(f"error: the controller is not built ({app})")

    output = REPO / "build" / "mic-button.bmp"
    import subprocess
    result = subprocess.run([str(app), "--render-icon", str(output)],
                            capture_output=True, text=True, timeout=60)
    if result.returncode != 0 or not output.exists():
        sys.exit(f"error: the icon was not rendered: {result.stderr}")

    data = output.read_bytes()
    if data[:2] != b"BM":
        sys.exit("error: the output is not a bitmap")
    width = struct.unpack_from("<i", data, 18)[0]
    height = abs(struct.unpack_from("<i", data, 22)[0])
    offset = struct.unpack_from("<I", data, 10)[0]

    # The glyph is drawn in green (the "audio is arriving" state): count the
    # green pixels to prove something was drawn.
    stride = ((width * 3 + 3) // 4) * 4
    green = 0
    for y in range(height):
        row = data[offset + y * stride: offset + y * stride + width * 3]
        for x in range(width):
            b, g, r = row[x * 3], row[x * 3 + 1], row[x * 3 + 2]
            if g > 120 and g > r + 40 and g > b + 40:
                green += 1

    print(f"  icon: {width}x{height}, {green} green pixels")
    if green < 200:
        sys.exit("error: the icon looks empty (too few lit pixels)")
    print("PASS: the mic button renders a visible glyph")

    check_tray_icons(output)
    print("PASS: the tray icons render, on a dark and a light taskbar")
    return 0


if __name__ == "__main__":
    sys.exit(main())
