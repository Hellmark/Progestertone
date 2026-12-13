#!/usr/bin/env python3
"""Writes firmware/main/menu_font.h: two bitmap fonts for the panel screen,
taken from the X11 misc-fixed fonts (public domain): 5x7 for labels and
6x10 for values. Printable ASCII only. Needs Pillow.

    python3 tools/font/make_font.py [/usr/share/fonts/X11/misc]
"""
import gzip
import io
import os
import sys

from PIL import PcfFontFile

FONTS = [("small", "5x7.pcf.gz"), ("big", "6x10.pcf.gz")]


def glyph_rows(font, code, w, h, ascent):
    """Rows of the glyph in a w x h cell, bit (w-1-x) of each row byte."""
    entry = font.glyph[code]
    if entry is None:
        return [0] * h
    _, dst, src, im = entry
    rows = [0] * h
    x0, y0, x1, y1 = dst  # relative to the origin, y up negative
    for y in range(im.size[1]):
        for x in range(im.size[0]):
            if im.getpixel((x, y)):
                cx = x0 + x
                cy = ascent + y0 + y
                if 0 <= cx < w and 0 <= cy < h:
                    rows[cy] |= 1 << (w - 1 - cx)
    return rows


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/X11/misc"
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, "..", "..", "firmware", "main", "menu_font.h")
    lines = [
        "/* Made by tools/font/make_font.py from the X11 misc-fixed fonts (public",
        " * domain). Printable ASCII, 32 to 126: a byte per row, the leftmost",
        " * pixel in the highest of the font's w bits. */",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
    ]
    for name, file in FONTS:
        with gzip.open(os.path.join(folder, file)) as f:
            font = PcfFontFile.PcfFontFile(io.BytesIO(f.read()))
        w, h = (int(v) for v in file.split(".")[0].split("x"))
        ascent = font.info.get("FONT_ASCENT")
        if ascent is None:
            # PcfFontFile keeps metrics per glyph; the misc-fixed cells have
            # one row of descent at 5x7 and two at 6x10.
            ascent = h - (1 if h == 7 else 2)
        else:
            ascent = int(ascent)
        lines.append("#define FONT_%s_W %d" % (name.upper(), w))
        lines.append("#define FONT_%s_H %d" % (name.upper(), h))
        lines.append("static const uint8_t FONT_%s[95][%d] = {" % (name.upper(), h))
        for code in range(32, 127):
            rows = glyph_rows(font, code, w, h, ascent)
            ch = chr(code)
            shown = {"\\": "backslash", "'": "quote"}.get(ch, ch)
            lines.append("    {%s}, /* %s */" % (", ".join("0x%02x" % r for r in rows), shown))
        lines.append("};")
        lines.append("")
    with open(out, "w") as f:
        f.write("\n".join(lines))
    print("wrote", os.path.normpath(out))


if __name__ == "__main__":
    main()
