#!/usr/bin/env python3
"""Big digits-only LVGL font (0-9 and ':') from a TTF, in the lv_font_conv "--no-compress --bpp 4" layout.

Used for the AOD clock: lv_font_conv needs npx/network, this needs only Pillow.
  python3 tools/gen_clock_font.py <font.ttf> <size> <name> > components/ui_theme/fonts/<name>.c
"""
import sys
from PIL import Image, ImageDraw, ImageFont

CHARS = "0123456789:"


def glyph(font, ch):
    x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")       # relative to the baseline origin, y down
    w, h = x1 - x0, y1 - y0
    img = Image.new("L", (w, h), 0)
    ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
    data = img.get_flattened_data() if hasattr(img, "get_flattened_data") else img.getdata()
    px = [v >> 4 for v in data]                           # 8 -> 4 bpp
    return {"w": w, "h": h, "ofs_x": x0, "ofs_y": -y1, "adv": round(font.getlength(ch) * 16), "px": px}


def main():
    path, size, name = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    font = ImageFont.truetype(path, size)
    glyphs = [glyph(font, c) for c in CHARS]
    top = max(g["ofs_y"] + g["h"] for g in glyphs)
    bottom = min(g["ofs_y"] for g in glyphs)

    out = [f"/* {name}: {CHARS!r} from {path.rsplit('/', 1)[-1]}, {size} px, 4 bpp (tools/gen_clock_font.py) */",
           '#include "lvgl.h"', "", "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {"]
    index, offsets = 0, []
    for g in glyphs:
        offsets.append(index)
        px = g["px"] + ([0] if len(g["px"]) % 2 else [])  # each glyph ends on a byte boundary
        data = [(px[i] << 4) | px[i + 1] for i in range(0, len(px), 2)]
        for i in range(0, len(data), 16):
            out.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
        index += len(data)
    out += ["};", "", "static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {",
            "    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},"]
    for g, off in zip(glyphs, offsets):
        out.append(f"    {{.bitmap_index = {off}, .adv_w = {g['adv']}, .box_w = {g['w']}, .box_h = {g['h']}, "
                   f".ofs_x = {g['ofs_x']}, .ofs_y = {g['ofs_y']}}},")
    out += ["};", "",
            "static const lv_font_fmt_txt_cmap_t cmaps[] = {",
            f"    {{.range_start = {ord(CHARS[0])}, .range_length = {len(CHARS)}, .glyph_id_start = 1,",
            "     .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY},",
            "};", "",
            "static const lv_font_fmt_txt_dsc_t font_dsc = {",
            "    .glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc, .cmaps = cmaps, .kern_dsc = NULL,",
            "    .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,",
            "};", "",
            f"const lv_font_t {name} = {{",
            "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
            "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
            f"    .line_height = {top - bottom},",
            f"    .base_line = {-bottom},",
            "    .subpx = LV_FONT_SUBPX_NONE,",
            "    .dsc = &font_dsc,",
            "    .fallback = NULL,",
            "    .user_data = NULL,",
            "};", ""]
    print("\n".join(out))


if __name__ == "__main__":
    main()
