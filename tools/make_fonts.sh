#!/bin/sh
# Build the LVGL fonts in main/fonts from the OFL fonts in tools/fonts.
set -eu
cd "$(dirname "$0")"
out=../main/fonts
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
# Fix the weight and map 0-9 to equal-width digits, so numbers do not shift.
python3 - "$tmp" <<'PY'
import sys
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
names = "zero one two three four five six seven eight nine".split()
for src, dst, axes in (("fonts/Inter.ttf", "inter", {"wght": 700, "opsz": 24}),
                       ("fonts/Montserrat-Italic.ttf", "race", {"wght": 800})):
    f = instantiateVariableFont(TTFont(src), axes)
    for table in f["cmap"].tables:
        for i, n in enumerate(names):
            if ord("0") + i in table.cmap:
                table.cmap[ord("0") + i] = n + ".tf"
    f.save(f"{sys.argv[1]}/{dst}.ttf")
PY
cp fonts/LilitaOne-Regular.ttf "$tmp/comic.ttf"
cp fonts/PressStart2P-Regular.ttf "$tmp/pixel.ttf"
conv() { npx -y lv_font_conv@1.5.3 --font "$tmp/$1.ttf" --size "$2" --bpp 4 --format lvgl \
    --no-compress --lv-include lvgl.h --lv-font-name "$1_$2" -o "$out/$1_$2.c" -r "$3" 2>/dev/null; }
digits=0x2D,0x2E,0x30-0x39,0xB0
ascii=0x20-0x7E,0xB0
conv inter 136 0x2D,0x30-0x39
conv inter 84 $digits
conv inter 34 $digits
conv inter 24 $digits
conv inter 17 $ascii
conv race 104 $digits
conv race 32 $ascii
conv race 20 $ascii
conv comic 96 $digits
conv comic 54 $digits
conv comic 22 $ascii
conv pixel 16 0x20-0x5F
conv pixel 64 $digits
