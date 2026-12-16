#!/usr/bin/env python3
"""Convert a LVGL v8 GUI Guider image C file (LV_IMG_CF_TRUE_COLOR[_ALPHA]) to PNG.

Uses the lossless `LV_COLOR_DEPTH == 32` section (B, G, R, A per pixel).
Then convert the PNG to LVGL 9 with:
  LVGLImage.py --ofmt C --cf RGB565A8 (or RGB565 for opaque images)
Usage: v8img_to_png.py input.c output.png   (needs pypng)
"""
import re
import sys

import png


def main(src, dst):
    text = open(src, encoding="utf-8").read()
    w = int(re.search(r"\.header\.w\s*=\s*(\d+)", text).group(1))
    h = int(re.search(r"\.header\.h\s*=\s*(\d+)", text).group(1))
    alpha = "TRUE_COLOR_ALPHA" in text
    sec = re.search(r"#if LV_COLOR_DEPTH == 32(.*?)#endif", text, re.S)
    if not sec:
        sys.exit(f"{src}: brak sekcji LV_COLOR_DEPTH == 32")
    data = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", sec.group(1))]
    if len(data) != w * h * 4:
        sys.exit(f"{src}: {len(data)} bajtów, oczekiwano {w * h * 4}")
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            b, g, r, a = data[(y * w + x) * 4:(y * w + x) * 4 + 4]
            row += [r, g, b, a if alpha else 255]
        rows.append(row)
    png.Writer(w, h, greyscale=False, alpha=True).write(open(dst, "wb"), rows)
    print(f"{dst}: {w}x{h} alpha={alpha}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
