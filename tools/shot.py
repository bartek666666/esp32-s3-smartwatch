#!/usr/bin/env python3
"""Screenshots from the watch console: decodes "SHOT name w h" ... "SHOTEND" blocks from a serial log
(the `shot NAME` command) into round PNGs.
  python3 tools/shot.py <serial.log> <out_dir>
"""
import base64
import sys
from pathlib import Path
from PIL import Image, ImageDraw


def main():
    log, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    name, size, chunks = None, None, []
    for line in log.read_text(errors="replace").splitlines():
        line = line.strip()
        if line.startswith("SHOT ") and len(line.split()) == 4:
            _, name, w, h = line.split()
            size, chunks = (int(w), int(h)), []
        elif line == "SHOTEND" and name:
            raw = base64.b64decode("".join(chunks))
            img = Image.frombytes("RGB", size, raw).convert("RGBA")
            mask = Image.new("L", size, 0)                     # the panel is round
            ImageDraw.Draw(mask).ellipse((0, 0, size[0] - 1, size[1] - 1), fill=255)
            img.putalpha(mask)
            img.save(out / f"{name}.png")
            print(f"{name}.png")
            name = None
        elif name:
            chunks.append(line)


if __name__ == "__main__":
    main()
