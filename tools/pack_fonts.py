"""Pack the game's bitmap fonts (extracted/fonts/<Name>.json from `TMNTExtract font`) into romfs/font/<Name>.fnt plus
an RGBA4 sheet <Name>_0.t3x (glyphs keep their colors: the embossed fonts have black inside; the text color multiplies them). Only the Latin range and common punctuation are kept (the English text the port draws).

Usage:
    py tools/pack_fonts.py <gameDir> <fontJsonDir> <romfsDir> Name...

.fnt (little endian): "TFNT", u16 glyphCount, i16 characterSpacing, i16 spaceSize, i16 fontSize, then per glyph
(sorted by code point): u32 code, u16 x, y, w, h (main glyph on the sheet), u16 ox, oy, ow, oh (outline; ow = 0 for
none), i16 offsetY, i16 kerning.
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

import xnb
from sheets import convert_sheet, shelf_pack

EXTRA = [8211, 8212, 8216, 8217, 8220, 8221, 8230]


def pack_font(game_dir, json_dir, romfs_dir, name):
    d = json.load(open(os.path.join(json_dir, name + ".json"), encoding="utf-8"))
    tex_base = os.path.join(game_dir, "Content", d["textureFilename"].replace("/", os.sep).replace("\\", os.sep))
    pages = {}

    def page(i):
        if i not in pages:
            pages[i] = xnb.load_texture(tex_base + str(i) + ".zxnb")
        return pages[i]

    codes = sorted(c for c in (int(k) for k in d["glyphs"]) if 33 <= c <= 255 or c in EXTRA)
    images = {}  # key -> RGBA image
    glyphs = []
    for code in codes:
        g = d["glyphs"][str(code)]
        x, y, w, h = g["zone"]
        images[("m", code)] = np.ascontiguousarray(page(g["main"])[y:y + h, x:x + w])
        has_outline = g["outlineTex"] >= 0 and g["outline"][2] > 0
        if has_outline:
            ox, oy, ow, oh = g["outline"]
            images[("o", code)] = np.ascontiguousarray(page(g["outlineTex"])[oy:oy + oh, ox:ox + ow])
        glyphs.append((code, g, has_outline))
    placed, sizes = shelf_pack([(k, img.shape[0], img.shape[1], 0) for k, img in images.items()], split=False)
    assert len(sizes) == 1, f"{name}: more than one sheet"
    sw, sh = sizes[0]
    canvas = np.zeros((sh, sw, 4), np.uint8)
    for k, (s, px, py) in placed.items():
        img = images[k]
        canvas[py:py + img.shape[0], px:px + img.shape[1]] = img
    os.makedirs(os.path.join(romfs_dir, "font"), exist_ok=True)
    png = os.path.join(romfs_dir, "font", name + "_0.png")
    Image.fromarray(canvas).save(png)
    convert_sheet(png, os.path.join(romfs_dir, "font", name + "_0.t3x"), "rgba4")
    os.remove(png)
    out = bytearray(b"TFNT" + struct.pack("<Hhhh", len(glyphs), d["characterSpacing"], d["spaceSize"], d["fontSize"]))
    for code, g, has_outline in glyphs:
        _, mx, my = placed[("m", code)]
        mh, mw = images[("m", code)].shape[:2]
        if has_outline:
            _, ox, oy = placed[("o", code)]
            oh, ow = images[("o", code)].shape[:2]
        else:
            ox = oy = ow = oh = 0
        out += struct.pack("<I8Hhh", code, mx, my, mw, mh, ox, oy, ow, oh, g["offsetY"], g["kerning"])
    with open(os.path.join(romfs_dir, "font", name + ".fnt"), "wb") as f:
        f.write(out)
    print(f"font/{name}.fnt: {len(glyphs)} glyphs, sheet {sw}x{sh}")


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    for name in sys.argv[4:]:
        pack_font(game_dir, json_dir, romfs_dir, name)


if __name__ == "__main__":
    main()
