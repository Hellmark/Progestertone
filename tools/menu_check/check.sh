#!/bin/sh
# Checks the panel menu (menu.c) on a PC: what each encoder sends, the
# pages, saving, and that every value fits on the screen. With a folder,
# also draws each page there, as PBM and (with Pillow) a 4x PNG.
set -e
here=$(cd "$(dirname "$0")" && pwd)
main="$here/../../firmware/main"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

gcc -O2 -std=c11 -Wall -Wextra -DMENU_CHECK -I"$main" -I"$work" "$here/check.c" "$main/menu.c" -o "$work/check"
if [ -n "$1" ]; then
    mkdir -p "$1"
    "$work/check" "$1"
    python3 - "$1" <<'PY' || echo "(no PNGs: Pillow missing)"
import glob, os, sys
from PIL import Image
for pbm in sorted(glob.glob(os.path.join(sys.argv[1], "*.pbm"))):
    im = Image.open(pbm).convert("L").point(lambda p: 255 - p)
    w, h = im.size
    im = im.resize((w * 4, h * 4), Image.NEAREST)
    im.save(pbm[:-4] + ".png")  # lit pixels white on black, as on the screen
PY
else
    "$work/check"
fi
