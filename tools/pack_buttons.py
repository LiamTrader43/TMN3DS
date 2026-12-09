"""Pack the button glyphs the HUD's button prompts show into romfs/menu: the game's Switch glyphs (Nintendo's
layout, like the 3DS's: A to accept). Each becomes <Name>.t3x (padded to a power of two, glyph at the top left)
and <Name>.btn (u16 width, u16 height of the glyph).

Usage:
    py tools/pack_buttons.py <gameDir> <romfsDir> [fontJsonDir (default extracted/fonts)]
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

import xnb
from sheets import convert_sheet, pow2
# (the exported game data: extracted/ in the repo, or TMN_EXTRACTED's, as tools/build_romfs.py sets it)
EXTRACTED = os.environ.get("TMN_EXTRACTED") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "extracted")

# ButtonRender.MENU_BUTTON_TEXTURES' Switch column: MenuAccept is ButtonA there; the HUD's prompts show the backflip's
# (A) and the special's (X), each with its "_Selected" look (the flash when it's pressed); menus show MenuCancel's (B).
BUTTONS = {n: "Global\\Controller\\Switch\\" + n for n in ("ButtonA", "ButtonA_Selected", "ButtonB", "ButtonX", "ButtonX_Selected",
                                                           # (the pause menu's move list: the port's other buttons,
                                                           # Y attack, L taunt, the D-pad)
                                                           "ButtonY", "ButtonLB", "ButtonArrowLeft", "ButtonArrowRight",
                                                           "ButtonArrowUp", "ButtonArrowDown",
                                                           # (the world map's camera pan: R)
                                                           "ButtonRB",
                                                           # (the How To Play's action flashes: each button's pressed
                                                           # look; its pages' L and R)
                                                           "ButtonB_Selected", "ButtonY_Selected", "ButtonLB_Selected",
                                                           "ButtonRB_Selected", "ButtonArrowLeft_Selected",
                                                           "ButtonArrowRight_Selected", "ButtonArrowUp_Selected",
                                                           "ButtonArrowDown_Selected")}
# The move list's icons between buttons, the options' value arrows, the popups' window (a nine-patch)
BUTTONS.update({n: "Menu\\Icons\\" + n for n in ("Comma", "Dash", "Plus", "PwrLvl3", "PwrLvl6", "PwrLvl8",
                                                # (co-op's: the party's players, the search again)
                                                "Party", "Refresh")})
BUTTONS.update({n: "HUD\\" + n for n in ("ArrowLeft", "ArrowRight")})
BUTTONS["WindowNinePatch"] = "Menu\\Window\\WindowNinePatch"
# SpeechBubbleFX's bubble (a nine-patch) and its tip
BUTTONS.update({n: "Menu\\SpeechBubbleRounded\\" + n for n in ("BubbleRoundedNinePatch", "BubbleRoundedTip")})
# The side mission menu's speech bubble (a nine-patch) and its tip, and the multiplayer dash's tooltip's
BUTTONS.update({n: "Menu\\SpeechBubble\\" + n for n in ("BubbleNinePatch", "BubbleTip_Bottom", "BubbleTip_Left")})
# A reviver's gauge (ReviveInstigator's GaugeBar: its background, its bar)
BUTTONS.update({"FillGaugeEmpty": "Menu\\FillGauge\\empty", "FillGaugeFull": "Menu\\FillGauge\\fullbar"})


# The 3DS's START button (ButtonStart3DS: the menus' MenuStart / MenuPause; the game's Switch glyph is its +): the
# Switch A's art with its letter taken out, stretched into a pill at its middle column, "START" in its place in
# NutshellNews' letters (their masks in the A's yellow)
START_TEXT = "START"
START_FONT = "NutshellNewsOutline"
LETTER_COLORS = ((255, 251, 63), (214, 143, 0))  # the A's letter and its shading


def start_glyph(game_dir, font_dir):
    a = xnb.load_texture(os.path.join(game_dir, "Content", "Global", "Controller", "Switch", "ButtonA.zxnb")).copy()
    h, w = a.shape[:2]
    letter = np.zeros((h, w), bool)
    for c in LETTER_COLORS:
        letter |= (a[..., 0] == c[0]) & (a[..., 1] == c[1]) & (a[..., 2] == c[2]) & (a[..., 3] > 0)
    ys, xs = np.nonzero(letter)
    top = int(ys.min())
    a[letter] = (0, 0, 0, 255)
    # the letters' masks (their main glyphs) and widths
    d = json.load(open(os.path.join(font_dir, START_FONT + ".json"), encoding="utf-8"))
    pages = {}
    masks = []
    for ch in START_TEXT:
        g = d["glyphs"][str(ord(ch))]
        x, y, gw, gh = g["zone"]
        page = g.get("main", 0)
        if page not in pages:
            base = os.path.join(game_dir, "Content", d["textureFilename"].replace("/", os.sep).replace("\\", os.sep))
            pages[page] = xnb.load_texture(base + str(page) + ".zxnb")
        masks.append((pages[page][y:y + gh, x:x + gw], g.get("kerning", 0), g.get("offsetY", 0)))
    spacing = d["characterSpacing"]
    text_w = sum(m.shape[1] for m, _, _ in masks) + sum(spacing + k for _, k, _ in masks[:-1])
    min_oy = min(oy for _, _, oy in masks)
    # (the black inside the ring at the letter's middle row: as wide as the text and a pixel either side)
    mid = w // 2
    row = (top + int(ys.max())) // 2
    left = mid
    while left > 0 and tuple(a[row, left - 1, :3]) == (0, 0, 0):
        left -= 1
    right = mid
    while right < w - 1 and tuple(a[row, right + 1, :3]) == (0, 0, 0):
        right += 1
    inside = right - left + 1
    extra = max(0, text_w + 2 - inside)
    out = np.concatenate([a[:, :mid], np.repeat(a[:, mid:mid + 1], extra + 1, axis=1), a[:, mid + 1:]], axis=1)
    x0 = left + (inside + extra - text_w) // 2
    for m, k, oy in masks:
        gh, gw = m.shape[:2]
        alpha = m[..., 3] if m.shape[2] == 4 else m[..., 0]
        y0 = top + oy - min_oy  # (on one baseline)
        region = out[y0:y0 + gh, x0:x0 + gw]
        on = alpha > 127
        region[on] = (255, 251, 63, 255)
        x0 += gw + spacing + k
    return out


def save_glyph(img, out_dir, name):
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


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    game_dir, romfs_dir = sys.argv[1:3]
    font_dir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(EXTRACTED, "fonts")
    out_dir = os.path.join(romfs_dir, "menu")
    os.makedirs(out_dir, exist_ok=True)
    for name, path in BUTTONS.items():
        save_glyph(xnb.load_texture(os.path.join(game_dir, "Content", path.replace("\\", os.sep) + ".zxnb")), out_dir, name)
    save_glyph(start_glyph(game_dir, font_dir), out_dir, "ButtonStart3DS")


if __name__ == "__main__":
    main()
