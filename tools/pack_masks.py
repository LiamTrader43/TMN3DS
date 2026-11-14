"""Pack the Puddle shader's masks: the puddle maps (PuddleRendererObject.PuddleMap: Stages 1, 4 and 5) and the Statue of
Tyranny's shadow mask (StatueOfTyranny.ShadowMaskPath, Stage 16), as alpha textures for the 3DS.

The game draws the mask first into a render target with depth (the Puddle shader: red pixels become an invisible
(1, 0, 0, 0) that still writes depth; clear ones are discarded), then the ripples or shadows behind it, so they only show
where the mask is clear. The 3DS port does the same with its depth buffer (stage.c stageMaskBegin): here each mask is an
a8 texture, opaque where the game's blocks, and a text file beside it with the mask's size (the texture is padded).

Usage:
    py tools/pack_masks.py <gameDir> <romfsDir>

Writes romfs/level/<Stage_NN>_<kind>.t3x and .txt ("<width> <height> <fx>": its size, and how many of the game's
pixels across each of its own is: a map wider than a texture can be is halved), kind puddles or statuemask.
"""
import os
import sys
import tempfile

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xnb  # noqa: E402
from sheets import convert_sheet  # noqa: E402

MASKS = [
    ("Stage_01", "puddles", r"2d\Level\Playfield\Stage\Stage_01\Level_01_Puddles"),
    ("Stage_04", "puddles", r"2d\Level\Playfield\Stage\Stage_04\Level_04_Puddles"),
    ("Stage_05", "puddles", r"2d\Level\Playfield\Stage\Stage_05\Level_05_Puddles"),
    ("Stage_16", "statuemask", r"2d\Level\Playfield\Stage\Stage_16\Level_16_Boss1_StatueShadowMask"),
]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    game_dir, romfs = sys.argv[1:3]
    out_dir = os.path.join(romfs, "level")
    os.makedirs(out_dir, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for stage, kind, rel in MASKS:
            src = os.path.join(game_dir, "Content", rel.replace("\\", os.sep) + ".zxnb")
            if not os.path.exists(src):
                print("missing", src)
                continue
            rgba = np.asarray(xnb.load_texture(src))
            h, w = rgba.shape[:2]
            # (the shader discards a pixel whose alpha is under 0.0015: every other one writes depth)
            block = rgba[:, :, 3] >= 1
            # (a 3DS texture is at most 1024 wide: a wider map is halved across, a pixel clear if either was)
            fx = 1
            while w // fx > 1024:
                fx *= 2
            if fx > 1:
                block = block[:, : (w // fx) * fx].reshape(h, w // fx, fx).all(axis=2)
                w //= fx
            img = np.zeros((h, w, 4), np.uint8)
            img[:, :, :3] = 255
            img[:, :, 3] = np.where(block, 255, 0)
            png = os.path.join(tmp, stage + kind + ".png")
            Image.fromarray(img, "RGBA").save(png)
            base = os.path.join(out_dir, "%s_%s" % (stage, kind))
            convert_sheet(png, base + ".t3x", "a8")
            with open(base + ".txt", "w") as f:
                f.write("%d %d %d\n" % (w, h, fx))
            print("%s_%s: %dx%d, %d blocked" % (stage, kind, w, h, int(block.sum())))


if __name__ == "__main__":
    main()
