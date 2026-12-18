#!/usr/bin/env python3
"""Screenshots from the watch console: decodes "SHOT name w h" ... "SHOTEND" blocks from a serial log
(the `shot NAME` command) into round PNGs. Each data line is "SEQ:base64" (48 bytes of RGB888); a
line damaged by other console output is dropped and stays black.
  python3 tools/shot.py <serial.log> <out_dir>
"""
import base64
import binascii
import re
import sys
from pathlib import Path
from PIL import Image, ImageDraw

LINE = re.compile(r"([0-9A-F]{5}):([A-Za-z0-9+/=]+)")
CHUNK = 48


def main():
    log, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    name, size, parts = None, None, {}
    for line in log.read_text(errors="replace").splitlines():
        line = line.strip()
        if line.startswith("SHOT ") and len(line.split()) == 4:
            _, name, w, h = line.split()
            size, parts = (int(w), int(h)), {}
        elif line == "SHOTEND" and name:
            raw = bytearray(size[0] * size[1] * 3)
            for seq, data in parts.items():
                raw[seq * CHUNK:seq * CHUNK + len(data)] = data[:len(raw) - seq * CHUNK]
            lost = (len(raw) + CHUNK - 1) // CHUNK - len(parts)
            img = Image.frombytes("RGB", size, bytes(raw)).convert("RGBA")
            mask = Image.new("L", size, 0)                     # the panel is round
            ImageDraw.Draw(mask).ellipse((0, 0, size[0] - 1, size[1] - 1), fill=255)
            img.putalpha(mask)
            img.save(out / f"{name}.png")
            print(f"{name}.png" + (f" ({lost} lines lost)" if lost else ""))
            name = None
        elif name and (m := LINE.fullmatch(line)):
            try:
                parts[int(m.group(1), 16)] = base64.b64decode(m.group(2))
            except binascii.Error:
                pass


if __name__ == "__main__":
    main()
