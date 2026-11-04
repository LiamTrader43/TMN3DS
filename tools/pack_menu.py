"""Pack a game menu (extracted/menu/<Name>.json from `TMNTExtract menu`) into romfs/menu/<Name>.mnu: its controls,
children flattened (their positions are already the screen's), with what drawing them needs.

Usage:
    py tools/pack_menu.py <menuJsonDir> <romfsDir> [Out=]Name[:Top,Top...]...

(Name:Top,... keeps only those top-level controls and what's in them: the parts of a big menu the port shows.
Out=Name:... writes them to menu/<Out>.mnu instead: one part of a menu as a file of its own. A NinePatchControl's
Size goes where a ColoredBoxControl's Dimensions do.)

.mnu (little endian): "TMNU", u32 count, then per control (252 bytes): char name[32], type[24], font[24],
text[64] (English), overrideString[32]; f32 x, y, scale; i32 alignment (0 left, 1 centered, 2 right); u8 textColor[4],
outlineColor[4], innerOutlineColor[4], outerOutlineColor[4], textColor2[4], boxColor[4]; i32 box[4]; i32 visible;
f32 dropShadowOffset[2]; u8 dropShadowColor[4]; i32 parent (the control's index, -1: none; a hidden control hides its
children).

Then "TMNX" and per control (424 bytes) what animated controls, gauges and tiled controls need: char animPath[96]
(romfs path, "" for none), startAnim[32]; i32 palette, startAnimFrame, width (a gauge's), flags (1 background left
enabled, 2 background right enabled, 4 bar left enabled, 8 bar right enabled, 16 background starts visible, 32 bar
starts visible, 64 horizontally flipped); char gauge animations [7][32] (background left, middle, right, bar left,
bar, bar right, bar tip); i32 barOffsetWidth; f32 repeat[2], tileOffset[2]; u8 startAnimColor[4]; f32 textOffset[2];
i32 case (0 normal, 1 lowercase, 2 uppercase); char formatString[16]; u8 pad[4].
"""
import json
import os
import struct
import sys

ALIGN = {"Left": 0, "Centered": 1, "Center": 1, "Right": 2}
# (types too long for the record's type)
TYPE_ALIASES = {"TiledAnimatedObjectControl": "TiledAnimatedObject"}


def s(v, n, field):
    b = (v or "").encode("utf-8")
    assert len(b) < n, f"{field}: {v!r} too long"
    return b + b"\0" * (n - len(b))


def rgba(v):
    return struct.pack("<4B", *(v or [0, 0, 0, 0]))


def flatten(o, out, parent=-1):
    index = len(out)
    out.append((o, parent))
    for c in o.get("children", []):
        flatten(c, out, index)


def short_text(o):
    """The control's text, or "" when it's longer than the record holds (the port reads such text, the title
    screen's legal lines, from its own strings file)."""
    t = text_of(o)
    if len((t or "").encode("utf-8")) >= 64:
        print(f"  {o.get('Name')}: text too long for the record, left out")
        return ""
    return t


def text_of(o):
    t = o.get("Text") or o.get("Title")
    return t["text"] if isinstance(t, dict) else ""


def anim_path(p):
    """A game animation set path (2d\\Animations\\X\\Y) as the port's romfs file (anim/X/Y.anm)."""
    if not p:
        return ""
    p = p.replace("\\", "/")
    if p.startswith("2d/Animations/"):
        p = p[len("2d/Animations/"):]
    return "anim/" + p + ".anm"


CASES = {"Normal": 0, "Lowercase": 1, "Uppercase": 2}
GAUGE_ANIMS = ["BackgroundLeftAnim", "BackgroundMiddleAnim", "BackgroundRightAnim", "BarLeftAnim", "BarAnim",
               "BarRightAnim", "BarTipAnim"]


def ext_record(o):
    flags = 0
    for bit, key, default in ((1, "BackgroundLeftEnabled", True), (2, "BackgroundRightEnabled", True),
                              (4, "BarLeftEnabled", True), (8, "BarRightEnabled", True),
                              (16, "BackgroundStartVisible", True), (32, "BarStartVisible", True),
                              (64, "StartHorizontalFlipped", False)):
        if o.get(key, default):
            flags |= bit
    rec = (s(anim_path(o.get("AnimationPath")), 96, "animPath") + s(o.get("StartAnim"), 32, "startAnim") +
           struct.pack("<4i", o.get("Palette") or 0, o.get("StartAnimFrame") or 0, o.get("Width") or 0, flags) +
           b"".join(s(o.get(k), 32, k) for k in GAUGE_ANIMS) +
           struct.pack("<i", o.get("BarOffsetWidth") or 0) +
           struct.pack("<4f", *(o.get("Repeat") or [1, 1]), *(o.get("TileOffset") or [0, 0])) +
           rgba(o.get("StartAnimColor") or [255, 255, 255, 255]) +
           struct.pack("<2f", *(o.get("TextOffset") or [0, 0])) +
           struct.pack("<i", CASES.get(o.get("Case") or "Normal", 0)) +
           s(o.get("FormatString"), 16, "formatString") + bytes(4))
    assert len(rec) == 424, len(rec)
    return rec


def pack_menu(json_dir, romfs_dir, name):
    out_name, eq, name = name.partition("=")
    if not eq:
        name, out_name = out_name, ""
    name, _, tops = name.partition(":")
    out_name = out_name or name
    keep = set(tops.split(",")) if tops else None
    controls = []
    for o in json.load(open(os.path.join(json_dir, name + ".json"), encoding="utf-8")):
        if keep is None or o.get("Name") in keep:
            flatten(o, controls)
    out = bytearray(b"TMNU" + struct.pack("<I", len(controls)))
    for o, parent in controls:
        pos = o.get("Position") or [0, 0, 0]
        # (a ButtonControl's is "Alignement")
        align = o.get("TextAlignement") or o.get("Alignment") or o.get("Alignement") or "Left"
        rec = (s(o.get("Name"), 32, "name") + s(TYPE_ALIASES.get(o["type"], o["type"]), 24, "type") + s(o.get("TextFont"), 24, "font") +
               s(short_text(o), 64, "text") + s(o.get("OverrideString"), 32, "override") +
               struct.pack("<3fi", pos[0], pos[1], o.get("Scale") or 1, ALIGN.get(align, 0)) +
               rgba(o.get("TextColor")) + rgba(o.get("OutlineColor")) + rgba(o.get("InnerOutlineColor")) +
               rgba(o.get("OuterOutlineColor")) + rgba(o.get("TextColor2", [255, 255, 255, 255])) + rgba(o.get("Color")) +
               struct.pack("<4i", *[int(v) for v in (o.get("Dimensions") or o.get("Size") or [0, 0, 0, 0])]) +
               struct.pack("<i", 1 if o.get("Visible", True) else 0) +
               struct.pack("<2f", *(o.get("DropShadowOffset") or [0, 0])) + rgba(o.get("DropShadowColor")) +
               struct.pack("<i", parent))
        assert len(rec) == 252
        out += rec
    out += b"TMNX"
    for o, _ in controls:
        out += ext_record(o)
    os.makedirs(os.path.join(romfs_dir, "menu"), exist_ok=True)
    with open(os.path.join(romfs_dir, "menu", out_name + ".mnu"), "wb") as f:
        f.write(out)
    print(f"menu/{out_name}.mnu: {len(controls)} controls")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    json_dir, romfs_dir = sys.argv[1:3]
    for name in sys.argv[3:]:
        pack_menu(json_dir, romfs_dir, name)


if __name__ == "__main__":
    main()
