"""Draw the port's front-end screens as the 3DS's top screen shows them (400x240), from the player's own copy of the
game: its menus' layouts (extracted/menu/<Name>.json, `TMNTExtract menu`), animation sets (extracted/anims,
`TMNTExtract anims`) and fonts (extracted/fonts, `TMNTExtract font`), with the pictures cut from the game's own
textures. Nothing of the game is stored in the repository: the PNGs go to a git-ignored folder.

What's drawn follows source/frontend.c (and source/menu.c, source/font.c): the game's 480x270 screen centered on the
top screen (40 px off each side, 15 off the top), the header and footer corner pieces moved to the 3DS screen's
corners, the selection lists as SelectionMenuControl draws them, the button prompts from the 3DS screen's bottom
right corner. Animations are shown as they are `--time` seconds into the screen.

Usage:
    py tools/mock_screens.py <gameDir> [outDir] [--time SECONDS] [--scale N] [screen...]

Screens: title, difficulty, continue, gameover (all by default). outDir defaults to extracted/mocks.
"""
import json
import math
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xnb  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTRACTED = os.path.join(ROOT, "extracted")
SCREEN_W, SCREEN_H, HUD_W, HUD_H = 400, 240, 480, 270
OX, OY = (SCREEN_W - HUD_W) / 2, (SCREEN_H - HUD_H) / 2

TEXT_SELECTED = (255, 251, 63, 255)  # GameColors.TextSelected
TEXT_DESELECTED = (255, 255, 255, 255)
BLACK = (0, 0, 0, 255)


# ---- The game's data ----

class Game:
    def __init__(self, game_dir):
        self.content = os.path.join(game_dir, "Content")
        self.textures = {}
        self.sets = {}
        self.fonts = {}
        self.strings = {}
        for name in ("SurvivalStrings", "FrontendStrings"):
            strings_path = os.path.join(EXTRACTED, "menu", name + ".json")
            if os.path.exists(strings_path):
                self.strings.update(json.load(open(strings_path, encoding="utf-8")))

    def texture(self, rel):
        """A game texture (Content-relative, no extension) as an HxWx4 array."""
        if rel not in self.textures:
            self.textures[rel] = xnb.load_texture(os.path.join(self.content, rel.replace("\\", os.sep) + ".zxnb"))
        return self.textures[rel]

    def anim_set(self, path, row=1):
        key = (path, row)
        if key not in self.sets:
            self.sets[key] = AnimSet(self, path, row)
        return self.sets[key]

    def font(self, name):
        if name not in self.fonts:
            self.fonts[name] = Font(self, name)
        return self.fonts[name]

    def string(self, sid, fallback=""):
        return self.strings.get(sid, fallback)


class AnimSet:
    """An animation set: its frames' pictures from the game's atlases (a paletted set in a palette row)."""

    def __init__(self, game, path, row):
        rel = path.replace("\\", "/")
        doc = json.load(open(os.path.join(EXTRACTED, "anims", rel + ".json"), encoding="utf-8"))
        src_dir = os.path.dirname(doc["source"].replace("\\", "/"))
        self.doc = doc
        self.atlases = [game.texture(src_dir + "/" + t) for t in doc["textures"][:max(1, doc["baseTextureCount"])]]
        if doc["palette"]:  # (pack_anims: the red channel is the palette index; index 0 transparent)
            palette = game.texture(src_dir + "/" + doc["palette"])
            clear = (palette[..., 3] == 0).all(axis=0)
            remap = np.arange(256, dtype=np.uint8)
            remap[clear[:256]] = 0
            if not clear[0]:
                swap = int(np.flatnonzero(clear)[0])
                remap[0] = swap
                palette = np.array(palette)
                palette[:, [0, swap]] = palette[:, [swap, 0]]
            colors = palette[min(row, palette.shape[0] - 1)]
            self.atlases = [colors[remap[a[..., 0]]] for a in self.atlases]
        self.anims = {a["name"].lower(): a for a in doc["animations"]}
        self.first = doc["animations"][0]["name"] if doc["animations"] else ""

    def frame_at(self, anim, t):
        """The frame `anim` (looping) shows t seconds in."""
        a = self.anims.get((anim or self.first).lower())
        if not a or not a["frames"]:
            return None
        total = sum(f["duration"] for f in a["frames"])
        if total > 0:
            t = math.fmod(t, total)
        for f in a["frames"]:
            if t < f["duration"]:
                return f
            t -= f["duration"]
        return a["frames"][-1]

    def picture(self, frame):
        x, y, w, h = frame["rect"]
        if w <= 0 or h <= 0:
            return None
        return self.atlases[frame["tex"]][y:y + h, x:x + w]


class Font:
    """A game bitmap font (the glyphs the port's font sheet keeps), drawn as source/font.c does."""

    def __init__(self, game, name):
        d = json.load(open(os.path.join(EXTRACTED, "fonts", name + ".json"), encoding="utf-8"))
        self.spacing, self.space = d["characterSpacing"], d["spaceSize"]
        self.glyphs = {int(k): g for k, g in d["glyphs"].items()}
        self.pages = {}
        self.base = d["textureFilename"]
        self.game = game

    def page(self, i):
        if i not in self.pages:
            self.pages[i] = self.game.texture(self.base + str(i))
        return self.pages[i]

    def glyph(self, code):
        g = self.glyphs.get(code)
        if g is None and code in (8211, 12540):
            g = self.glyphs.get(ord("-"))
        return g

    def width(self, text):
        w = 0
        for i, ch in enumerate(text):
            code = ord(ch)
            if code in (32, 160):
                w += self.space
                continue
            g = self.glyph(code)
            if not g:
                continue
            w += g["zone"][2]
            if i + 1 < len(text):
                w += self.spacing + g["kerning"]
        return w

    def draw(self, canvas, text, x, y, color, outline=None, gradient=None):
        px, prev = x, 0
        for i, ch in enumerate(text):
            code = ord(ch)
            if code in (32, 160):
                px += self.space
                prev = code
                continue
            g = self.glyph(code)
            if not g:
                prev = code
                continue
            top = y + g["offsetY"]
            if outline and outline[3] > 0 and g["outlineTex"] >= 0 and g["outline"][2] > 0:
                ox, oy, ow, oh = g["outline"]
                img, dx = self.page(g["outlineTex"])[oy:oy + oh, ox:ox + ow], 0
                if outline[3] < 255 and prev not in (0, 32):  # (a translucent outline skips its first column)
                    img, dx = img[:, 1:], 1
                blit(canvas, img, px + dx, top, outline)
            zx, zy, zw, zh = g["zone"]
            img = self.page(g["main"])[zy:zy + zh, zx:zx + zw]
            if gradient:  # (fontDrawGradient: row r of the glyph from color to color2)
                for r in range(zh):
                    t = min(max((r + g["offsetY"] + 18) / 10.0, 0.0), 1.0)
                    c = tuple(int(gradient[0][k] + (gradient[1][k] - gradient[0][k]) * t) for k in range(4))
                    blit(canvas, img[r:r + 1], px, top + r, c)
            else:
                blit(canvas, img, px, top, color)
            px += zw
            if i + 1 < len(text):
                px += self.spacing + g["kerning"]
            prev = code


# ---- Drawing ----

def blit(canvas, img, x, y, tint=(255, 255, 255, 255)):
    """Draws img (HxWx4, straight alpha) at (x, y), its color multiplied by tint (C2D's multiply tint)."""
    if img is None:
        return
    x, y = int(math.floor(x)), int(math.floor(y))
    h, w = img.shape[:2]
    x0, y0, x1, y1 = max(x, 0), max(y, 0), min(x + w, canvas.shape[1]), min(y + h, canvas.shape[0])
    if x0 >= x1 or y0 >= y1:
        return
    src = img[y0 - y:y1 - y, x0 - x:x1 - x].astype(np.float32) * (np.array(tint, np.float32) / 255.0)
    a = src[..., 3:4] / 255.0
    dst = canvas[y0:y1, x0:x1]
    dst[..., :3] = src[..., :3] * a + dst[..., :3] * (1 - a)


def draw_text_aligned(canvas, font, text, x, y, alignment, color, outline=None):
    """menuDrawTextAligned"""
    if not text:
        return
    if alignment == 1:
        x -= math.ceil(font.width(text) * 0.5)
    elif alignment == 2:
        x -= font.width(text)
    font.draw(canvas, text, round(x), round(y), color, outline)


def draw_title(canvas, font, text, x, y, alignment, color, color2, inner, outer):
    """menuDrawTitle: the outer outline 3 px out, the inner within 2 px, then the text's gradient"""
    if not text:
        return
    x, y = math.floor(x), math.floor(y)
    w = font.width(text)
    left = x - math.ceil(w * 0.5) if alignment == 1 else x - w if alignment == 2 else x
    for p in range(3):
        for j in range(-3, 4):
            for k in range(-3, 4):
                aj, ak = abs(j), abs(k)
                px, py = round(left + j), round(y + k)
                if p == 0 and (aj >= 3 or ak >= 3):
                    font.draw(canvas, text, px, py, outer)
                elif p == 1 and aj < 3 and ak < 3:
                    font.draw(canvas, text, px, py, inner)
                elif p == 2 and j == 0 and k == 0:
                    font.draw(canvas, text, px, py, None, gradient=(color, color2))


ALIGN = {"Left": 0, "Centered": 1, "Center": 1, "Right": 2}


def rgba(v, default=(255, 255, 255, 255)):
    return tuple(v) if v else default


class Menu:
    """A menu's controls in drawing order (its tree flattened), each with what the screen changes about it."""

    def __init__(self, game, name, keep=None):
        doc = json.load(open(os.path.join(EXTRACTED, "menu", name + ".json"), encoding="utf-8"))
        self.game = game
        self.controls = []
        self.dialogs = {}

        def walk(o, parent, root):
            c = {"d": o, "parent": parent, "visible": bool(o.get("Visible", True)), "dx": 0.0, "dy": 0.0,
                 "anim": o.get("StartAnim") or "", "color": rgba(o.get("StartAnimColor")), "text": None,
                 "root": root}
            if keep is not None and root not in keep:
                c["visible"] = False
            self.controls.append(c)
            for ch in o.get("children", []):
                walk(ch, c, root)

        for top in doc:
            walk(top, None, top.get("Name"))
        frontend = os.path.join(ROOT, "romfs", "menu", "Frontend.txt")
        if os.path.exists(frontend):  # (the DialogControls' box parameters: tools/pack_frontend.py)
            for line in open(frontend, encoding="utf-8"):
                f = line.rstrip("\n").split("\t")
                if f[0] == "dialog" and f[1] == name:
                    self.dialogs[f[2]] = [float(v) for v in f[3:9]] + [f[9] == "1"]
        self.selection_hook = None
        # (survival's screens, frontend_survival.inl: their NinePatchControls drawn in this window texture, their
        # gauges and tiled controls; None: neither, as the other screens have them)
        self.window = None

    def find(self, name):
        for c in self.controls:
            if c["d"].get("Name") == name:
                return c
        return None

    def shown(self, c):
        while c:
            if not c["visible"]:
                return False
            c = c["parent"]
        return True

    def draw(self, canvas, t):
        for c in self.controls:
            if not self.shown(c):
                continue
            d = c["d"]
            x, y = OX + d["Position"][0] + c["dx"], OY + d["Position"][1] + c["dy"]
            kind = d["type"]
            if kind == "SelectionMenuControl":
                if self.selection_hook:
                    self.selection_hook(canvas, d, x, y)
                continue
            if self.window is not None and kind == "NinePatchControl":  # (svNinePatch: 8 px corners)
                nine_patch(canvas, self.window, 8, math.floor(x), math.floor(y), c.get("width") or d["Size"][2],
                           d["Size"][3])
                continue
            if self.window is not None and kind == "AnimatedGaugeBar":
                gauge(canvas, self.game, d, math.floor(x), math.floor(y), c.get("ratio", 1.0))
                continue
            if kind in ("AnimatedObjectControl", "TiledAnimatedObjectControl") and d.get("AnimationPath"):
                path, row = c.get("set") or (d["AnimationPath"], d.get("Palette") or 1)
                aset = self.game.anim_set(path, row)
                f = aset.frame_at(c["anim"], 0 if c.get("still") else t)
                tiles = d["Repeat"][0] if self.window is not None and kind == "TiledAnimatedObjectControl" else 1
                step = d["TileOffset"][0] if tiles > 1 and d["TileOffset"][0] > 0 else 1
                if f and c["color"][3] > 0:
                    for k in range(tiles):
                        blit(canvas, aset.picture(f), math.floor(x + k * step) + f["pos"][0], math.floor(y) + f["pos"][1],
                             c["color"])
                continue
            font_name = d.get("TextFont")
            if not font_name:
                continue
            font = self.game.font(font_name)
            align = ALIGN.get(d.get("TextAlignement") or d.get("Alignment") or "Left", 0)  # (pack_menu.py's order)
            if kind == "MenuTitleHeader":
                text = (c["text"] if c["text"] is not None else d.get("TitleOverride") or d["Title"]["text"]).upper()
                draw_title(canvas, font, text, x, y, align, rgba(d.get("TextColor")), rgba(d.get("TextColor2")),
                           rgba(d.get("InnerOutlineColor")), rgba(d.get("OuterOutlineColor")))
            elif kind == "MenuTextControl":
                text = c["text"] if c["text"] is not None else d.get("OverrideString") or d["Text"]["text"]
                if d.get("Case") == "Uppercase":
                    text = text.upper()
                outline = rgba(c.get("outline") or d.get("OutlineColor"), (0, 0, 0, 0))
                draw_text_aligned(canvas, font, text, x, y, align, c.get("textColor") or rgba(d.get("TextColor")),
                                  outline if outline[3] else None)
            elif kind == "DialogControl" and d.get("Name") in self.dialogs:
                self.draw_dialog(canvas, c, font, x, y)

    def draw_dialog(self, canvas, c, font, x, y):
        """A DialogControl's first box of lines (Dialog's layout: lines no wider than its text width), centered"""
        d = c["d"]
        box_w, box_h, tox, toy, lox, loy, center = c.get("dialog") or self.dialogs[d["Name"]]
        text = c["text"] if c["text"] is not None else d["Text"]["text"] or self.game.string(d["Text"]["id"])
        if d.get("Case") == "Uppercase":
            text = text.upper()
        text_w = box_w - tox * 2
        per_box = int((box_h - toy * 2) / loy) if loy > 0 else 1
        lines = []
        for para in text.split("\n"):
            line = ""
            for word in para.split(" "):
                cand = word if not line else line + " " + word
                if line and font.width(cand) > text_w:
                    lines.append(line)
                    line = word
                else:
                    line = cand
            lines.append(line)
        vx, vy = x + tox + (math.ceil(text_w / 2) if center else 0), y + toy
        color, outline = rgba(d.get("TextColor")), rgba(d.get("OutlineColor"), (0, 0, 0, 0))
        for line in lines[:per_box]:
            zx = -math.floor(font.width(line) / 2) if center else 0
            font.draw(canvas, line, round(vx + zx), round(vy), color, outline if outline[3] else None)
            vx += lox
            vy += loy


def anchor_corners(menu):
    """(the corner pieces at the 3DS screen's corners, as the button prompts are)"""
    header, footer = menu.find("Header"), menu.find("Footer")
    if header:
        header["dx"], header["dy"] = -OX, -OY
    if footer:  # (its own place, relative to the header's: from the game screen's corner to the 3DS screen's)
        footer["dx"], footer["dy"] = OX, OY


def selection_list(game, items, selected, centered, cursor_anim, cursor_off, stripes_off, cursor_tint):
    """SelectionMenuControl.Render: the cursor first (CursorDrawnOver false), then each item: the stripes behind it
    unless selected, its text (TextSelectionItem, upper case, outlined black)"""
    cursor = game.anim_set("2d/Animations/Menu/Common/Cursor/Cursor")
    stripes = game.anim_set("2d/Animations/Menu/Common/Stripes/Stripes")
    cf, sf = cursor.frame_at(cursor_anim, 0), stripes.frame_at(cursor_anim, 0)

    def hook(canvas, d, x, y):
        blit(canvas, cursor.picture(cf), math.floor(x + cursor_off[0]) + cf["pos"][0],
             math.floor(y + cursor_off[1] + 24 * selected) + cf["pos"][1], cursor_tint)
        for k, text in enumerate(items):
            iy = y + 24 * k
            sel = k == selected
            if not sel:
                blit(canvas, stripes.picture(sf), math.floor(x + stripes_off[0]) + sf["pos"][0],
                     math.floor(iy + stripes_off[1]) + sf["pos"][1])
            font = game.font("BigAppleEmboss" if sel else "BigAppleOutline")
            draw_text_aligned(canvas, font, text.upper(), x, iy, 1 if centered else 0,
                              TEXT_SELECTED if sel else TEXT_DESELECTED, BLACK)
    return hook


def button_prompts(game, canvas, cancel):
    """ButtonDisplay (frontend.c drawButtonPrompts): A and its OK icon, then B and its Back icon, from 9 px in from the
    3DS screen's bottom right"""
    icons = game.anim_set("2d/Animations/Menu/Common/Icons/Icons")
    glyphs = [game.texture("Global/Controller/Switch/ButtonA"), game.texture("Global/Controller/Switch/ButtonB")]
    frames = [icons.frame_at("OkWhite", 0), icons.frame_at("BackWhite", 0)]
    n = 2 if cancel else 1
    button_off, text_off, icon_off = (0, 2), (-1, -3), (2, 0)
    x, y = SCREEN_W - 9.0, SCREEN_H - 9.0
    for k in range(n):
        x -= frames[k]["rect"][2] + button_off[0] + text_off[0] + glyphs[k].shape[1]
    x += button_off[0] + text_off[0]
    for k in range(n):
        gh, gw = glyphs[k].shape[:2]
        by = int(gh / 4.0) + button_off[1]
        blit(canvas, glyphs[k], math.floor(x), math.floor(y + by) - gh - 1)
        x += gw + icon_off[0]
        f = frames[k]
        blit(canvas, icons.picture(f), math.floor(x) + f["pos"][0], math.floor(y + icon_off[1]) + f["pos"][1])
        x += f["rect"][2] + button_off[0]


# ---- The screens ----

def title_screen_base(game, t):
    menu = Menu(game, "MainMenu", keep={"TitleScreen"})
    label, banner = menu.find("PressAnyButton"), menu.find("StartBanner")
    # (StateTitleScreen's pulse t seconds in)
    snap = lambda v: math.floor(v * 32.0 + 0.5) / 32.0
    a = snap(min(max(math.cos(t * 4.0) * 0.5 + 0.6, 0.0), 1.0))
    a2 = snap(min(max(math.cos(t * 2.0) * 0.3 + 0.6, 0.6), 1.0))
    if label:
        tc = rgba(label["d"].get("TextColor"))
        label["textColor"] = tc[:3] + (int(255 * a),)
        label["outline"] = (91, 53, 140, int(255 * a))
    if banner:
        banner["color"] = (255, 255, 255, int(255 * a2))
    return menu, None


# (frontend.c's 3DS title layout, TITLE_LOGO_SHIFT: the logo, its banner and the prompt this far left; the legal lines' box the 3DS screen's width less
# 4 px a side, its lines centered on it, a line higher to hold the fourth line the narrower box needs)
FIT_LOGO_SHIFT = -32
FIT_LEGAL_MARGIN = 4


def screen_title(game, t):
    menu, prompts = title_screen_base(game, t)
    for name in ("TitleLogo", "StartBanner", "PressAnyButton"):
        c = menu.find(name)
        if c:
            c["dx"] = FIT_LOGO_SHIFT
    legal = menu.find("LegalLines")
    if legal and "LegalLines" in menu.dialogs:
        box_w, box_h, tox, toy, lox, loy, center = menu.dialogs["LegalLines"]
        d = legal["d"]
        width = SCREEN_W - 2 * FIT_LEGAL_MARGIN
        font = game.font(d["TextFont"])
        # (the copyright's second and third lines as one paragraph, wrapped evenly over as few lines as the box's
        # width allows: no word left alone on a line)
        text = d["Text"]["text"] or game.string("mnuTitleLegal")
        parts = text.split("\n")
        if len(parts) == 3:
            parts = [parts[0], parts[1] + " " + parts[2]]
        lines = [line for p in parts for line in balanced_wrap(font, p, width)]
        legal["text"] = "\n".join(lines)
        legal["dialog"] = [width, toy * 2 + loy * len(lines), tox, toy, lox, loy, center]
        # (its box from 4 px in; its last line's lowest pixels (3 below the baseline) 4 px above the bottom)
        legal["dx"] = FIT_LEGAL_MARGIN - (OX + d["Position"][0])
        last = OY + d["Position"][1] + toy + loy * (len(lines) - 1)
        legal["dy"] = (SCREEN_H - FIT_LEGAL_MARGIN - 3) - last
    return menu, prompts


def balanced_wrap(font, text, width):
    """The words in as few lines as fit `width`, the longest line as short as can be"""
    words = text.split(" ")

    def line_w(i, j):  # (the line as one string, as frontend.c's balancedWrap measures it)
        return font.width(" ".join(words[i:j]))

    for n in range(1, len(words) + 1):
        # best[i][k]: the smallest longest line for words[i:] in k lines (and its first break)
        memo = {}

        def best(i, k):
            if (i, k) in memo:
                return memo[(i, k)]
            if k == 1:
                w = line_w(i, len(words))
                r = (w, len(words)) if w <= width else (float("inf"), len(words))
            else:
                r = (float("inf"), len(words))
                for j in range(i + 1, len(words) - k + 2):
                    w = line_w(i, j)
                    if w > width:
                        break
                    rest = best(j, k - 1)[0]
                    if max(w, rest) < r[0]:
                        r = (max(w, rest), j)
            memo[(i, k)] = r
            return r

        if best(0, n)[0] != float("inf"):
            lines, i, k = [], 0, n
            while k > 0:
                j = best(i, k)[1]
                lines.append(" ".join(words[i:j]))
                i, k = j, k - 1
            return lines
    return [text]


def screen_difficulty(game, t):
    menu = Menu(game, "MainMenu", keep={"Background", "Header", "DifficultyGroup", "Portrait"})
    anchor_corners(menu)
    items = [game.string(s, s) for s in ("mnuEasy", "mnuNormal", "mnuHard")]
    menu.selection_hook = selection_list(game, items, 1, False, "Right", (192, -6), (192, -7), TEXT_SELECTED)
    return menu, True


def gameover_menu(game, state):
    menu = Menu(game, "GameOver")
    anchor_corners(menu)
    for c in menu.controls:
        if c["d"]["type"] == "NinePatchControl":
            c["visible"] = False
    for name, vis in (("GameOverMenuSelection", False), ("ContinueGroup", state == "continue"),
                      ("GameOverGroup", state == "gameover")):
        c = menu.find(name)
        if c:
            c["visible"] = vis
    # (frontend.c: the text centered on the 3DS screen's height, 20 px lower)
    for name in ("MenuTitle", "ContinueTitle", "RemainingContinues", "ContinueMenuSelection"):
        c = menu.find(name)
        if c:
            c["dy"] = 20
    return menu


def screen_continue(game, t):
    menu = gameover_menu(game, "continue")
    items = [game.string(s, s) for s in ("mnuContinueContinue", "mnuContinueAbandon")]
    menu.selection_hook = selection_list(game, items, 0, True, "Center", (0, -6), (0, -6), (255, 255, 255, 255))
    remaining = menu.find("RemainingContinues")
    if remaining:  # (FloatTextControl: its format with Normal's starting continues)
        d = remaining["d"]
        fmt = game.string("mnuContinueRemainingContinues", d.get("FormatLocID", {}).get("text", "{0}"))
        remaining["extra"] = (fmt.replace("{0}", "4").upper(), d)
    return menu, False


def screen_gameover(game, t):
    return gameover_menu(game, "gameover"), False


# ---- The crystal collection (source/frontend_survival.inl: crystalsOpen, crystalsDraw) ----

# (the heroes' crystals the mock shows: as the SURVIVAL_TEST build's test_crystals gives them, the others none)
MOCK_CRYSTALS = {"Leo": (3, 1, 12, 2, 1, 99), "Michelangelo": (1, 1, 0, 0, 2, 0), "Donatello": (0, 4, 0, 0, 0, 0),
                 "April": (1, 1, 1, 1, 0, 0)}
CRYSTAL_GRAY = (100, 100, 100, 255)  # CrystalCollectionMenu.CRYSTAL_UNSELECTED_COLOR
TEXT_GRAY = (128, 128, 128, 255)     # Color.Gray


def frontend_data():
    """romfs/menu/Frontend.txt's characters (unlocked: no unlock condition) and survival power levels"""
    heroes, levels = [], []
    for line in open(os.path.join(ROOT, "romfs", "menu", "Frontend.txt"), encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if f[0] == "character" and len(f) >= 16:
            c = f[4]
            heroes.append({"name": f[1], "project": f[2], "full": f[3], "locked": len(f) > 16 and f[16] != "-",
                           "color": (int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16), int(c[6:8], 16)),
                           "palettes": [int(v) for v in f[11:16]]})
        elif f[0] == "survivalpower":
            levels.append({"type": int(f[1]), "amount": int(f[2]), "crystals": int(f[3]), "unlocks": f[4]})
    return [h for h in heroes if not h["locked"]], levels


def power_progress(levels, total):
    """svLevelProgress: the level, its count text, its gauge's ratio"""
    level = 0
    for i, lv in enumerate(levels):
        if total >= lv["crystals"]:
            level = i + 1
    if level >= len(levels):
        return level, "MAX", 1.0
    req = lambda n: levels[min(max(n, 0), len(levels) - 1)]["crystals"]
    base = req(level - 1) if level > 0 else 0
    need, have = req(level) - base, total - base
    return level, "%d/%d" % (have, need), have / need if need else 0.0


def frame_at_start(aset, anim):
    a = aset.anims.get(anim.lower())
    return a["frames"][0] if a and a["frames"] else None


def blit_frame(canvas, aset, f, x, y, tint=(255, 255, 255, 255), flipped=False, clip_w=None):
    """animDrawFrameColored: the frame at (x, y) (its own offset), mirrored about x when flipped, its width cut"""
    if not f:
        return
    pic = aset.picture(f)
    if pic is None:
        return
    if clip_w is not None:
        pic = pic[:, :max(0, int(clip_w))]
    if flipped:
        blit(canvas, pic[:, ::-1], math.floor(x) - f["pos"][0] - pic.shape[1], math.floor(y) + f["pos"][1], tint)
    else:
        blit(canvas, pic, math.floor(x) + f["pos"][0], math.floor(y) + f["pos"][1], tint)


def nine_patch(canvas, tex, margin, x, y, w, h):
    """drawNinePatch: the corners as they are, the edges and middle stretched"""
    th, tw = tex.shape[:2]
    m = margin
    sx, sw = [0, m, tw - m], [m, tw - 2 * m, m]
    sy, sh = [0, m, th - m], [m, th - 2 * m, m]
    dx, dw = [x, x + m, x + w - m], [m, w - 2 * m, m]
    dy, dh = [y, y + m, y + h - m], [m, h - 2 * m, m]
    for r in range(3):
        for c in range(3):
            if dw[c] <= 0 or dh[r] <= 0:
                continue
            part = tex[sy[r]:sy[r] + sh[r], sx[c]:sx[c] + sw[c]]
            img = np.array(Image.fromarray(part.astype(np.uint8)).resize((int(dw[c]), int(dh[r])), Image.NEAREST))
            blit(canvas, img, dx[c], dy[r])


def gauge(canvas, game, d, x, y, ratio, width=None):
    """AnimatedGaugeBar.RenderInner (svGauge): its background's middle repeated over its width, the bar to its ratio"""
    aset = game.anim_set(d["AnimationPath"], d.get("Palette") or 1)
    w = width if width is not None else d["Width"]
    mid, bar = frame_at_start(aset, d["BackgroundMiddleAnim"]), frame_at_start(aset, d["BarAnim"])
    if mid:
        mw, px, n = mid["rect"][2], x, w
        while mw > 0 and n > 0:
            blit_frame(canvas, aset, mid, px, y, clip_w=n if n < mw else None)
            px, n = px + mw, n - mw
    if bar and ratio > 0:
        full = (w - d.get("BarOffsetWidth", 0) * 2) * min(ratio, 1.0)
        bw, drawn = bar["rect"][2], 0
        while bw > 0 and drawn < full:
            blit_frame(canvas, aset, bar, x + drawn, y, clip_w=int(full - drawn) if drawn + bw > full else None)
            drawn += bw


# The 3DS layout of the crystal collection (frontend_survival.inl's CRYSTALS_*; the list's rows with their crystals,
# as the game's): the hero's panels narrower, from PANEL_X to 4 px in from the right edge, the hero sprite kept at
# their top right; the rows' gauges GAUGE_W wide, the crystals CRYSTAL_PITCH apart from CRYSTAL_X (the first's middle); the list's cursor and
# stripes cut at the panels; the Back prompt at the bottom left (9 px in, as it is from the right), off the panels
FIT_PANEL_X, FIT_PANEL_RIGHT = 194, 396
FIT_GAUGE_W = 40
FIT_CRYSTAL_X, FIT_CRYSTAL_PITCH = 95, 17
FIT_SET_DX = (-2, -6, -15)  # (the crystal sets' pairs and labels, each this far from their place on the panel)


def screen_crystals(game, t, fit=False, selected=0, sprite_anim="Idle", sprite_t=None, original=False):
    """The crystal collection: the port's first layout (the game's at the 3DS screen's edges); `fit`: the port's layout
    now (FIT_*); `original`: the game's own 480x270 screen
    (with OX, OY 0 and the screen 480x270: as the game draws it, the rows with their crystals)"""
    heroes, levels = frontend_data()
    menu = Menu(game, "CrystalCollection")
    menu.window = game.texture("Menu/Window/WindowNinePatch")
    hero = heroes[selected]
    crystals = MOCK_CRYSTALS.get(hero["name"], (0,) * 6)
    total = sum(crystals)

    def subtree(name):
        top = menu.find(name)
        out = []
        for c in menu.controls:
            p = c
            while p and p is not top:
                p = p["parent"]
            if p is top:
                out.append(c)
        return out

    for name in ("CharacterListItemGroup", "CharacterLevelGroup", "CharSprite"):  # (drawn by hand)
        menu.find(name)["visible"] = False
    panel_dx = (FIT_PANEL_X - (OX * 2 + menu.find("CharProgressionBackground")["d"]["Position"][0])) if fit else 0
    old_w = menu.find("CharProgressionBackground")["d"]["Size"][2]
    new_w = FIT_PANEL_RIGHT - FIT_PANEL_X if fit else old_w
    for name in ("CharacterData", "CrystalSets"):  # (svPlace: at the 3DS screen's right edge)
        for c in subtree(name):
            c["dx"] = OX + panel_dx
    for name in ("Header", "Title", "ArrowDown"):  # (...and its left edge)
        for c in subtree(name):
            c["dx"] = -OX
    menu.find("ArrowUp")["visible"] = False  # (the list at its top)
    sprite = menu.find("CharSprite")
    sprite["dx"] = OX + (new_w - old_w + panel_dx if fit else 0)  # (the hero at the panel's right edge)
    for name in ("CharProgressionBackground", "CrystalSets"):
        menu.find(name)["width"] = new_w
    if fit:
        for k in range(3):
            for name in ("SetCrystal%d" % (k * 2), "SetCrystal%d" % (k * 2 + 1), "SetCrystalPalette%d" % k):
                for c in subtree(name):
                    c["dx"] += FIT_SET_DX[k]
        header = menu.find("MenuTextControl")  # ("Crystal Sets": centered on the panel as it was)
        header["dx"] += round((new_w - old_w) * 110 / old_w)
    # UpdateWithSelection
    menu.find("Title")["text"] = game.string("mnuCrystals", "Crystals")
    menu.find("CharName")["text"] = hero["full"]
    level, count, ratio = power_progress(levels, total)
    menu.find("CharLevelValue")["text"] = str(level)
    menu.find("CharCrystalCount")["text"] = count
    menu.find("CharLevelGauge")["ratio"] = ratio
    menu.find("CharLevelIcon")["color"] = hero["color"]
    hud = "2d/Animations/HUD/PlayerHUD/%s/%s" % (hero["name"], hero["name"])
    for k in range(6):
        c = menu.find("SetCrystal%d" % k)
        c["color"] = (255, 255, 255, 255) if crystals[k] else CRYSTAL_GRAY
        c["still"] = not crystals[k]
    for k in range(3):
        got = crystals[k * 2] > 0 and crystals[k * 2 + 1] > 0
        menu.find("SetCrystalPalette%d" % k)["textColor"] = (255, 255, 255, 255) if got else TEXT_GRAY
        sq = menu.find("SetCrystalPalette%dSquare" % k)
        sq["set"] = (hud, hero["palettes"][k])
        sq["color"] = (255, 255, 255, 255) if got else CRYSTAL_GRAY

    canvas = np.zeros((SCREEN_H, SCREEN_W, 4), np.float32)
    canvas[..., 3] = 255
    clip = FIT_PANEL_X - 1 if fit else None

    def hook(canvas, d, x, y):  # (crystalsDrawCursors, then the rows: crystalsDrawRow)
        cursor = game.anim_set("2d/Animations/Menu/Common/Cursor/Cursor")
        stripes = game.anim_set("2d/Animations/Menu/Common/Stripes/Stripes")
        lx, ly = d["Position"][0], OY + d["Position"][1]
        for k in range(min(6, len(heroes))):
            aset = cursor if k == selected else stripes
            blit_frame(canvas, aset, frame_at_start(aset, "Leftshort"), lx, ly + 25 * k, clip_w=clip)
        g = menu.find("CharacterListItemGroup")
        gx = g["d"]["Position"][0]
        for k in range(min(6, len(heroes))):
            draw_row(canvas, game, menu, heroes[k], levels, -gx, OY + 25 * k, fit, original)

    menu.selection_hook = hook
    menu.draw(canvas, t)

    def draw_sprite():  # (CharSprite: Idle, facing left, its first palette)
        d = sprite["d"]
        aset = game.anim_set("2d/Animations/Players/%s/%s" % (hero["project"], hero["project"]), 1)
        blit_frame(canvas, aset, aset.frame_at(sprite_anim, t if sprite_t is None else sprite_t),
                   OX + d["Position"][0] + sprite["dx"], OY + d["Position"][1], flipped=True)

    # (the port draws the sprite over the power levels' list; the game's menu under it: CharSprite comes before
    # PowerLevelsGroup in CharProgressionBackground's children)
    if fit or original:
        draw_sprite()
    draw_levels(canvas, game, menu, hero, levels, total, hud)
    if not fit and not original:
        draw_sprite()
    back_prompt(game, canvas, left=fit)
    return Image.fromarray(np.clip(canvas, 0, 255).astype(np.uint8)[..., :3])


def find_in(menu, name, top):
    for c in menu.controls:
        if c["d"].get("Name") != name:
            continue
        p = c["parent"]
        while p and p is not top:
            p = p["parent"]
        if p is top:
            return c
    return None


def draw_row(canvas, game, menu, hero, levels, x, y, fit, original=False):
    """crystalsDrawRow: the row's parts at their places (the list item group's, moved to the row), the hero's face,
    level and gauge; with `fit`, its crystals and their counts too (CrystalCollectionCharacterSelectionItem.Setup's
    SetupCrystal: paused, white if had, else gray, the count when there's one)"""
    g = menu.find("CharacterListItemGroup")
    crystals = MOCK_CRYSTALS.get(hero["name"], (0,) * 6)
    level, _, ratio = power_progress(levels, sum(crystals))
    pos = lambda c: (x + c["d"]["Position"][0], y + c["d"]["Position"][1])
    for name in ("BackgroundTip",):
        c = find_in(menu, name, g)
        aset = game.anim_set(c["d"]["AnimationPath"], 1)
        blit_frame(canvas, aset, frame_at_start(aset, c["anim"]), *pos(c))
    c = find_in(menu, "Background", g)
    aset = game.anim_set(c["d"]["AnimationPath"], 1)
    f = frame_at_start(aset, c["anim"])
    px, py = pos(c)
    for k in range(c["d"]["Repeat"][0]):
        blit_frame(canvas, aset, f, px + k * c["d"]["TileOffset"][0], py)
    c = find_in(menu, "CharacterListItemGauge", g)
    gauge(canvas, game, c["d"], *pos(c), ratio, FIT_GAUGE_W if fit else None)
    c = find_in(menu, "CharacterListItemLevelIcon", g)
    aset = game.anim_set(c["d"]["AnimationPath"], 1)
    blit_frame(canvas, aset, frame_at_start(aset, c["anim"]), *pos(c), hero["color"])
    c = find_in(menu, "CharacterListItemLevelValue", g)
    draw_text_aligned(canvas, game.font(c["d"]["TextFont"]), str(level), *pos(c), 1, (255, 255, 255, 255), BLACK)
    c = find_in(menu, "CharacterListItemHeroFace", g)
    aset = game.anim_set("2d/Animations/Menu/LevelComplete/%s/%s" % (hero["name"], hero["name"]), 1)
    blit_frame(canvas, aset, frame_at_start(aset, hero["name"] + "portrait"), *pos(c))
    if not fit and not original:
        return
    for k in range(6):
        c = find_in(menu, "CharacterListItemCrystal%d" % k, g)
        aset = game.anim_set(c["d"]["AnimationPath"], c["d"].get("Palette") or 1)
        cx = FIT_CRYSTAL_X + FIT_CRYSTAL_PITCH * k if fit else x + c["d"]["Position"][0]
        cy = y + c["d"]["Position"][1]
        blit_frame(canvas, aset, frame_at_start(aset, c["anim"]), cx, cy,
                   (255, 255, 255, 255) if crystals[k] else CRYSTAL_GRAY)
        t = find_in(menu, "CrystalCount%d" % k, c)
        if crystals[k]:
            td = t["d"]
            draw_text_aligned(canvas, game.font(td["TextFont"]), str(min(crystals[k], 99)),
                              cx + td["Position"][0] - c["d"]["Position"][0], cy + td["Position"][1] - c["d"]["Position"][1],
                              0, rgba(td.get("TextColor")), rgba(td.get("OutlineColor")))


def draw_levels(canvas, game, menu, hero, levels, total, hud):
    """crystalsDrawLevels: the power levels' list (CharacterLevelGroup's clones, 12 px apart)"""
    grp = menu.find("CharacterLevelGroup")
    st, ds, pl = (find_in(menu, n, grp) for n in ("CharacterLevelStatus", "CharacterLevelDesc", "CharacterLevelPalette"))
    sd, dd = st["d"], ds["d"]
    sf, df = game.font(sd["TextFont"]), game.font(dd["TextFont"])
    unlocked, locked = game.string("mnuRewardUnlocked").upper(), game.string("mnuRewardLocked").upper()
    desc_x = sd["Position"][0] + max(sf.width(unlocked), sf.width(locked)) + 10
    dx = OX + grp["dx"]
    for k, lv in enumerate(levels):
        got = total >= lv["crystals"]
        color = (255, 255, 255, 255) if got else TEXT_GRAY
        y = OY + 12 * k
        draw_text_aligned(canvas, sf, unlocked if got else locked, dx + sd["Position"][0], y + sd["Position"][1], 0, color)
        tx = desc_x
        if lv["type"] == 5:  # (a palette: its square first)
            aset = game.anim_set(hud, hero["palettes"][lv["amount"] - 1])
            f = frame_at_start(aset, "Palettesquare")
            if f:
                blit_frame(canvas, aset, f, dx + desc_x - f["pos"][0], y + pl["d"]["Position"][1], color)
                tx += f["rect"][2] + 3
        draw_text_aligned(canvas, df, game.string(lv["unlocks"], lv["unlocks"]), dx + tx, y + dd["Position"][1], 0, color)


def back_prompt(game, canvas, left=False):
    """drawPrompts(false, true): B and its Back icon, 9 px in from the 3DS screen's bottom right (or, `left`, its
    bottom left)"""
    icons = game.anim_set("2d/Animations/Menu/Common/Icons/Icons")
    glyph = game.texture("Global/Controller/Switch/ButtonB")
    f = icons.frame_at("BackWhite", 0)
    button_off, text_off, icon_off = (0, 2), (-1, -3), (2, 0)
    y = SCREEN_H - 9.0
    if left:
        x = 9.0
    else:
        x = SCREEN_W - 9.0 - (f["rect"][2] + button_off[0] + text_off[0] + glyph.shape[1]) + button_off[0] + text_off[0]
    gh, gw = glyph.shape[:2]
    blit(canvas, glyph, math.floor(x), math.floor(y + int(gh / 4.0) + button_off[1]) - gh - 1)
    x += gw + icon_off[0]
    blit(canvas, icons.picture(f), math.floor(x) + f["pos"][0], math.floor(y + icon_off[1]) + f["pos"][1])


SCREENS = {"title": screen_title, "difficulty": screen_difficulty, "continue": screen_continue,
           "gameover": screen_gameover, "crystals": lambda game, t: screen_crystals(game, t),
           "crystals_fit": lambda game, t: screen_crystals(game, t, fit=True)}


def render(game, name, t):
    r = SCREENS[name](game, t)
    if isinstance(r, Image.Image):  # (a screen drawn whole)
        return r
    menu, prompts = r
    canvas = np.zeros((SCREEN_H, SCREEN_W, 4), np.float32)
    canvas[..., 3] = 255
    menu.draw(canvas, t)
    for c in menu.controls:  # (FloatTextControls the screen fills in)
        if c.get("extra") and menu.shown(c):
            text, d = c["extra"]
            draw_text_aligned(canvas, game.font(d["TextFont"]), text, OX + d["Position"][0], OY + d["Position"][1] + c["dy"],
                              ALIGN.get(d.get("TextAlignement"), 0), rgba(d.get("TextColor")),
                              rgba(d.get("OutlineColor"), (0, 0, 0, 0)))
    if prompts is not None:
        button_prompts(game, canvas, prompts)
    return Image.fromarray(np.clip(canvas, 0, 255).astype(np.uint8)[..., :3])


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    t, scale, rest = 2.18, 2, []
    i = 0
    while i < len(args):
        if args[i] == "--time":
            t = float(args[i + 1])
            i += 2
        elif args[i] == "--scale":
            scale = int(args[i + 1])
            i += 2
        else:
            rest.append(args[i])
            i += 1
    game = Game(rest[0])
    out_dir = rest[1] if len(rest) > 1 and rest[1] not in SCREENS else os.path.join(EXTRACTED, "mocks")
    names = [n for n in rest[1:] if n in SCREENS] or list(SCREENS)
    os.makedirs(out_dir, exist_ok=True)
    for name in names:
        img = render(game, name, t)
        if scale > 1:
            img = img.resize((SCREEN_W * scale, SCREEN_H * scale), Image.NEAREST)
        path = os.path.join(out_dir, name + ".png")
        img.save(path)
        print(path)


if __name__ == "__main__":
    main()
