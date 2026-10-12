"""Pack the button glyphs the HUD's button prompts show into romfs/menu: the game's Switch glyphs (Nintendo's
layout, like the 3DS's: A to accept). Each becomes <Name>.t3x (padded to a power of two, glyph at the top left)
and <Name>.btn (u16 width, u16 height of the glyph).

Usage:
    py tools/pack_buttons.py <gameDir> <romfsDir>
"""
import os
import struct
import sys

import numpy as np
from PIL import Image

import xnb
from sheets import convert_sheet, pow2

# ButtonRender.MENU_BUTTON_TEXTURES' Switch column: MenuAccept is ButtonA there; the HUD's prompts show the backflip's
# (A) and the special's (X), each with its "_Selected" look (the flash when it's pressed); menus show MenuCancel's (B).
BUTTONS = {n: "Global\\Controller\\Switch\\" + n for n in ("ButtonA", "ButtonA_Selected", "ButtonB", "ButtonX", "ButtonX_Selected")}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    game_dir, romfs_dir = sys.argv[1:3]
    out_dir = os.path.join(romfs_dir, "menu")
    os.makedirs(out_dir, exist_ok=True)
    for name, path in BUTTONS.items():
        img = xnb.load_texture(os.path.join(game_dir, "Content", path.replace("\\", os.sep) + ".zxnb"))
        h, w = img.shape[:2]
        canvas = np.zeros((pow2(h), pow2(w), 4), np.uint8)
        canvas[:h, :w] = img
        png = os.path.join(out_dir, name + ".png")
        Image.fromarray(canvas).save(png)
        translucent = bool(((img[..., 3] > 0) & (img[..., 3] < 255)).any())
        convert_sheet(png, os.path.join(out_dir, name + ".t3x"), "rgba8" if translucent else "rgba5551")
        os.remove(png)
        with open(os.path.join(out_dir, name + ".btn"), "wb") as f:
            f.write(struct.pack("<HH", w, h))
        print(f"menu/{name}.t3x: {w}x{h}")


if __name__ == "__main__":
    main()
